#include <stdexcept>
#include <optional>
#include "upstream/callback_context_handoff.hpp"

namespace
{
    struct ThreadExitException final : public std::exception
    {
        const char *what() const noexcept override
        {
            return "PS2 Thread Exit";
        }
    };
}

static void throwIfTerminated(const std::shared_ptr<ThreadInfo> &info)
{
    if (info && info->terminated.load())
    {
        throw ThreadExitException();
    }
}

// Blocks on `cv` with the guest-execution lock released. The guest lock is re-acquired
// *without* holding `lock` (lock order: guest lock, then host mutexes; re-acquiring it
// while holding `lock` deadlocks against a running thread that needs `lock`), then
// `lock` is re-taken and `pred` re-checked, since the state may have changed in between.
template <typename Lock, typename Cv, typename Pred>
static void waitReleasingGuest(PS2Runtime *runtime, Lock &lock, Cv &cv, Pred pred)
{
    for (;;)
    {
        {
            PS2Runtime::GuestExecutionReleaseScope releaseGuestExecution(runtime);
            cv.wait(lock, pred);
            lock.unlock();
        }
        lock.lock();
        if (pred())
            return;
    }
}

static void waitWhileSuspended(const std::shared_ptr<ThreadInfo> &info, PS2Runtime *runtime = nullptr)
{
    if (!info)
        return;

    std::unique_lock<std::mutex> lock(info->m);
    if (info->suspendCount > 0)
    {
        info->status = THS_SUSPEND;
        info->waitType = TSW_NONE;
        info->waitId = 0;
        waitReleasingGuest(runtime, lock, info->cv, [&]()
                           { return info->suspendCount == 0 || info->terminated.load(); });
        if (info->terminated.load())
        {
            throw ThreadExitException();
        }
        info->status = THS_RUN;
    }
}

static std::shared_ptr<ThreadInfo> lookupThreadInfo(int tid)
{
    std::lock_guard<std::mutex> lock(g_thread_map_mutex);
    auto it = g_threads.find(tid);
    if (it != g_threads.end())
    {
        return it->second;
    }
    return nullptr;
}

static std::shared_ptr<ThreadInfo> ensureCurrentThreadInfo(R5900Context *ctx)
{
    const int tid = g_currentThreadId;
    std::lock_guard<std::mutex> lock(g_thread_map_mutex);
    auto it = g_threads.find(tid);
    if (it != g_threads.end())
    {
        return it->second;
    }

    auto info = std::make_shared<ThreadInfo>();
    info->started = true;
    info->status = THS_RUN;
    info->currentPriority = info->priority;
    info->suspendCount = 0;
    if (ctx)
    {
        info->entry = ctx->pc;
        info->stack = getRegU32(ctx, 29);
        info->gp = getRegU32(ctx, 28);
    }
    info->waitType = TSW_NONE;
    info->waitId = 0;

    g_threads.emplace(tid, info);
    return info;
}

static std::shared_ptr<SemaInfo> lookupSemaInfo(int sid)
{
    std::lock_guard<std::mutex> lock(g_sema_map_mutex);
    auto it = g_semas.find(sid);
    if (it != g_semas.end())
    {
        return it->second;
    }
    return nullptr;
}

static std::shared_ptr<EventFlagInfo> lookupEventFlagInfo(int eid)
{
    std::lock_guard<std::mutex> lock(g_event_flag_map_mutex);
    auto it = g_eventFlags.find(eid);
    if (it != g_eventFlags.end())
    {
        return it->second;
    }
    return nullptr;
}

static void setRegU32(R5900Context *ctx, int reg, uint32_t value)
{
    if (!ctx || reg < 0 || reg > 31)
        return;
    auto* sourceRuntime=reo_parent_natural::currentRuntime();
    uint8_t* rdram=sourceRuntime?sourceRuntime->memory().getRDRAM():nullptr;
    SET_GPR_U32(ctx, reg, value);
}

static std::chrono::microseconds alarmTicksToDuration(uint16_t ticks)
{
    constexpr uint64_t kAlarmTickUsec = 64u; // Approximate EE H-SYNC tick period.
    const uint64_t clampedTicks = (ticks == 0u) ? 1u : static_cast<uint64_t>(ticks);
    return std::chrono::microseconds(clampedTicks * kAlarmTickUsec);
}

static void ensureAlarmWorkerRunning()
{
    std::lock_guard<std::mutex> workerLock(g_alarm_worker_mutex);
    if (g_alarm_worker_stop.load(std::memory_order_acquire) || g_alarm_worker.joinable())
        return;
    g_alarm_worker = std::thread([]()
                                 {
            while (!g_alarm_worker_stop.load(std::memory_order_acquire))
            {
                std::shared_ptr<AlarmInfo> readyAlarm;
                {
                    std::unique_lock<std::mutex> lock(g_alarm_mutex);
                    while (!readyAlarm)
                    {
                        if (g_alarm_worker_stop.load(std::memory_order_acquire))
                            return;
                        if (g_alarms.empty())
                        {
                            g_alarm_cv.wait(lock);
                            continue;
                        }

                        auto nextIt = std::min_element(g_alarms.begin(), g_alarms.end(),
                                                       [](const auto &a, const auto &b)
                                                       {
                                                           return a.second->dueAt < b.second->dueAt;
                                                       });
                        if (nextIt == g_alarms.end())
                        {
                            g_alarm_cv.wait(lock);
                            continue;
                        }

                        const auto now = std::chrono::steady_clock::now();
                        if (nextIt->second->dueAt > now)
                        {
                            g_alarm_cv.wait_until(lock, nextIt->second->dueAt);
                            continue;
                        }

                        readyAlarm = nextIt->second;
                        g_alarms.erase(nextIt);
                    }
                }

                if (!readyAlarm || !readyAlarm->runtime || !readyAlarm->rdram || !readyAlarm->handler)
                {
                    continue;
                }
                if (g_alarm_worker_stop.load(std::memory_order_acquire) || readyAlarm->runtime->isStopRequested())
                    continue;
                if (!readyAlarm->runtime->hasFunction(readyAlarm->handler))
                {
                    continue;
                }

                try
                {
                    constexpr uint32_t kAlarmCallbackStackSize = 0x4000u;
                    thread_local PS2Runtime *s_alarmStackRuntime = nullptr;
                    thread_local uint32_t s_alarmStackTop = 0u;
                    if (s_alarmStackRuntime != readyAlarm->runtime || s_alarmStackTop == 0u)
                    {
                        s_alarmStackRuntime = readyAlarm->runtime;
                        s_alarmStackTop = readyAlarm->runtime->reserveAsyncCallbackStack(kAlarmCallbackStackSize, 16u);
                    }

                    R5900Context callbackCtx{};
                    setRegU32(&callbackCtx, 28, readyAlarm->gp);
                    setRegU32(&callbackCtx, 29,
                              (s_alarmStackTop != 0u) ? s_alarmStackTop : (PS2_RAM_SIZE - 0x10u));
                    setRegU32(&callbackCtx, 31, 0);
                    setRegU32(&callbackCtx, 4, static_cast<uint32_t>(readyAlarm->id));
                    setRegU32(&callbackCtx, 5, static_cast<uint32_t>(readyAlarm->ticks));
                    setRegU32(&callbackCtx, 6, readyAlarm->commonArg);
                    setRegU32(&callbackCtx, 7, 0);
                    callbackCtx.pc = readyAlarm->handler;

                    PS2Runtime::RecompiledFunction func = readyAlarm->runtime->lookupFunction(readyAlarm->handler);
                    // Alarm handlers are interrupt context: atomic w.r.t. guest threads.
                    PS2Runtime::GuestExecutionScope alarmExecution(readyAlarm->runtime);
                    if (!g_alarm_worker_stop.load(std::memory_order_acquire) && !readyAlarm->runtime->isStopRequested())
                        func(readyAlarm->rdram, &callbackCtx, readyAlarm->runtime);
                }
                catch (const ThreadExitException &)
                {
                }
                catch (const std::exception &e)
                {
                    static int alarmExceptionLogs = 0;
                    if (alarmExceptionLogs < 8)
                    {
                        std::cerr << "[SetAlarm] callback exception: " << e.what() << std::endl;
                        ++alarmExceptionLogs;
                    }
                }
            } });
}

static void requestAlarmWorkerStop()
{
    {
        // Pair with the waiter's predicate/empty-queue check to prevent a
        // stop notification from being lost immediately before cv.wait().
        std::lock_guard<std::mutex> lock(g_alarm_mutex);
        g_alarm_worker_stop.store(true, std::memory_order_release);
    }
    g_alarm_cv.notify_all();
}

static void joinAlarmWorker()
{
    requestAlarmWorkerStop();
    std::thread worker;
    {
        std::lock_guard<std::mutex> lock(g_alarm_worker_mutex);
        if (g_alarm_worker.joinable())
        {
            if (g_alarm_worker.get_id() == std::this_thread::get_id())
                throw std::logic_error("Alarm worker cannot join itself");
            worker = std::move(g_alarm_worker);
        }
    }
    if (worker.joinable())
        worker.join();
}

static void rpcCopyToRdram(uint8_t *rdram, uint32_t dst, uint32_t src, size_t size)
{
    if (!rdram || size == 0)
        return;

    constexpr size_t kMaxRpcTransferBytes = 1u * 1024u * 1024u;
    const size_t clampedSize = std::min(size, kMaxRpcTransferBytes);
    if (clampedSize != size)
    {
        static uint32_t warnCount = 0;
        if (warnCount < 8)
        {
            std::cerr << "[SifCallRpc] clamping copy size from " << size
                      << " to " << clampedSize
                      << " bytes (dst=0x" << std::hex << dst
                      << " src=0x" << src << std::dec << ")" << std::endl;
            ++warnCount;
        }
    }

    for (size_t i = 0; i < clampedSize; ++i)
    {
        const uint32_t dstAddr = dst + static_cast<uint32_t>(i);
        const uint32_t srcAddr = src + static_cast<uint32_t>(i);
        uint8_t *dstPtr = getMemPtr(rdram, dstAddr);
        const uint8_t *srcPtr = getConstMemPtr(rdram, srcAddr);
        if (!dstPtr || !srcPtr)
        {
            break;
        }
        *dstPtr = *srcPtr;
    }
}

static void rpcZeroRdram(uint8_t *rdram, uint32_t dst, size_t size)
{
    if (!rdram || size == 0)
        return;

    constexpr size_t kMaxRpcTransferBytes = 1u * 1024u * 1024u;
    const size_t clampedSize = std::min(size, kMaxRpcTransferBytes);
    if (clampedSize != size)
    {
        static uint32_t warnCount = 0;
        if (warnCount < 8)
        {
            std::cerr << "[SifCallRpc] clamping zero size from " << size
                      << " to " << clampedSize
                      << " bytes (dst=0x" << std::hex << dst << std::dec << ")" << std::endl;
            ++warnCount;
        }
    }

    for (size_t i = 0; i < clampedSize; ++i)
    {
        const uint32_t dstAddr = dst + static_cast<uint32_t>(i);
        uint8_t *dstPtr = getMemPtr(rdram, dstAddr);
        if (!dstPtr)
        {
            break;
        }
        *dstPtr = 0;
    }
}

static bool readStackU32(uint8_t *rdram, uint32_t sp, uint32_t offset, uint32_t &out)
{
    uint8_t *ptr = getMemPtr(rdram, sp + offset);
    if (!ptr)
        return false;
    out = *reinterpret_cast<uint32_t *>(ptr);
    return true;
}

enum class RpcInvokeExitReason
{
    Returned,
    NullPc,
    MissingFunction,
    StepLimit,
    SamePcLimit
};

static const char *rpcInvokeExitReasonName(RpcInvokeExitReason reason)
{
    switch (reason)
    {
    case RpcInvokeExitReason::Returned:
        return "returned";
    case RpcInvokeExitReason::NullPc:
        return "null-pc";
    case RpcInvokeExitReason::MissingFunction:
        return "missing-function";
    case RpcInvokeExitReason::StepLimit:
        return "step-limit";
    case RpcInvokeExitReason::SamePcLimit:
        return "same-pc-limit";
    default:
        return "unknown";
    }
}

static bool rpcInvokeFunction(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime,
                              uint32_t funcAddr, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t *outV0)
{
    if (!runtime || !ctx)
        return false;

    constexpr uint32_t kRpcInvokeStackSize = 0x4000u;
    constexpr uint32_t kRpcInvokeReturnSentinel = 0x00FFF000u;
    constexpr uint32_t kRpcInvokeMaxSteps = 0x8000u;

    bool ownedCallback = false;
    uint32_t ownedStackBase = 0u;
    reo_parent_natural::CallbackFrameHandle frame;
    try
    {
        // The original helper itself owns setup, invocation authority and the
        // return boundary. Callees retain their existing explicit guest waits.
        PS2Runtime::GuestExecutionScope helperExecution(runtime);
        reo_source_instrumentation::EntryScope callerSource(runtime,ctx);
        auto target = reo_source_instrumentation::selectedTarget(rdram);
        ownedCallback = target && (target->ownsAnySource() || target->readyForSelection());
        if (!funcAddr || !runtime->hasFunction(funcAddr) || runtime->isStopRequested())
        {
            if (ownedCallback)
                throw std::runtime_error("Owned RPC callback has no genuine callable source entry");
            return false;
        }

        std::optional<R5900Context> cpuContext;
        R5900Context *callback = nullptr;
        if (ownedCallback)
        {
            target->requireHealthy();
            auto *issuer = dynamic_cast<reo_parent_natural::CallbackContextTarget*>(target.get());
            if (!issuer)
                throw std::runtime_error("Owned RPC callback has no actual Context loan issuer");
            // Each actual invocation has its own stack, including nested
            // callbacks. Allocation is host heap bookkeeping; never zero or
            // reseed GPU-owned stack bytes from a CPU shadow.
            ownedStackBase = runtime->guestMalloc(kRpcInvokeStackSize,16u);
            if (!ownedStackBase || ownedStackBase > PS2_RAM_SIZE-kRpcInvokeStackSize)
                throw std::runtime_error("Owned RPC callback stack allocation failed");
            const reo_parent_natural::RpcCallbackControls controls{
                funcAddr,{a0,a1,a2,a3},
                (ownedStackBase+kRpcInvokeStackSize)&~0xFu,kRpcInvokeReturnSentinel};
            // RpcCallbackInvocation's constructor is private to this genuine
            // static helper. A caller cannot supply an unauthenticated copy.
            const auto invocation = reo_parent_natural::RpcCallbackInvocationHandle(
                new reo_parent_natural::RpcCallbackInvocation(*runtime,*ctx,controls));
            frame = issuer->forkActualRpcCallback(invocation);
            if (!frame || !frame->ownsNumericLanes())
                throw std::runtime_error("Owned RPC callback did not retain its actual opaque Context");
            callback = &frame->context();
        }
        else
        {
            // Ordinary CPU callbacks retain the original Context/control
            // behavior. First graphics ownership in this clone remains an
            // explicit unimplemented source boundary in the owner.
            cpuContext.emplace(reo_source_instrumentation::checkedSnapshot(*ctx,runtime));
            callback = &*cpuContext;
            setRegU32(callback,4,a0);setRegU32(callback,5,a1);
            setRegU32(callback,6,a2);setRegU32(callback,7,a3);
            thread_local uint32_t s_rpcInvokeStackBase = 0u;
            thread_local uint32_t s_rpcInvokeStackTop = 0u;
            if (s_rpcInvokeStackTop == 0u)
            {
                const uint32_t stackBase = runtime->guestMalloc(kRpcInvokeStackSize,16u);
                if (stackBase != 0u)
                {
                    s_rpcInvokeStackBase = stackBase;
                    s_rpcInvokeStackTop = (stackBase+kRpcInvokeStackSize)&~0xFu;
                }
            }
            if (s_rpcInvokeStackTop != 0u) setRegU32(callback,29,s_rpcInvokeStackTop);
            (void)s_rpcInvokeStackBase;
            setRegU32(callback,31,kRpcInvokeReturnSentinel);
            callback->pc = funcAddr;
        }

        reo_source_instrumentation::EntryScope callbackSource(runtime,callback);
        const auto actualPc = [&]() { return REO_SOURCE_READ(callback,callback->pc); };
        uint32_t steps = 0u,lastPc = 0xFFFFFFFFu,samePcCount = 0u;
        RpcInvokeExitReason exitReason = RpcInvokeExitReason::MissingFunction;
        uint32_t pc = actualPc();
        while (pc != 0u && pc != kRpcInvokeReturnSentinel &&
               runtime->hasFunction(pc) && steps < kRpcInvokeMaxSteps)
        {
            if (runtime->isStopRequested())
                throw std::runtime_error("RPC callback execution was stopped before return");
            if (pc == lastPc)
            {
                ++samePcCount;
                if (samePcCount > 0x2000u)
                {
                    exitReason = RpcInvokeExitReason::SamePcLimit;
                    break;
                }
            }
            else {lastPc=pc;samePcCount=0u;}
            const auto func = runtime->lookupFunction(pc);
            func(rdram,callback,runtime);
            ++steps;pc=actualPc();
        }

        if (pc == 0u) exitReason = RpcInvokeExitReason::NullPc;
        else if (steps >= kRpcInvokeMaxSteps) exitReason = RpcInvokeExitReason::StepLimit;
        else if (!runtime->hasFunction(pc)) exitReason = RpcInvokeExitReason::MissingFunction;

        if (frame)
        {
            if (pc != 0u && pc != kRpcInvokeReturnSentinel)
                throw std::runtime_error("Owned RPC callback stopped at an unsupported source boundary");
            // Only the issuer's scalar lease is read. Restore/fence the caller
            // before publishing this host result or freeing the actual stack.
            const uint32_t result = outV0 ? frame->returnedScalarV0() : 0u;
            frame->closeAfterActualCallbackReturn();
            if (outV0) *outV0=result;
            runtime->guestFree(ownedStackBase);ownedStackBase=0u;
        }
        else if (outV0) *outV0=getRegU32(callback,2);

        if (pc == kRpcInvokeReturnSentinel) return true;
        static std::atomic<uint32_t> s_rpcInvokeFailureLogs{0u};
        constexpr uint32_t kMaxRpcInvokeFailureLogs = 64u;
        if (s_rpcInvokeFailureLogs.fetch_add(1u,std::memory_order_relaxed)<kMaxRpcInvokeFailureLogs)
        {
            std::cerr << "[SyscallOverride:invoke-failed] func=0x" << std::hex << funcAddr
                      << " exitPc=0x" << pc;
            // After an owned close, the child's shadow is no longer the active
            // image. No RA or numerical word is read from it for diagnostics.
            if (!frame) std::cerr << " ra=0x" << getRegU32(callback,31);
            std::cerr << std::dec << " steps=" << steps
                      << " reason=" << rpcInvokeExitReasonName(exitReason) << std::endl;
        }
        return false;
    }
    catch (...)
    {
        // Unfinished owned frames retain their stack allocation through the
        // actual stop/drain. Their destructor requests stop, never completion.
        if (ownedCallback || frame)
        {
            frame.reset();
            reo_parent_natural::throwOwnedSourceFailure(runtime);
        }
        reo_parent_natural::rethrowOwnedSourceFailure(runtime);
        throw;
    }
}

static uint32_t rpcAllocPacketAddr(uint8_t *rdram)
{
    if (kRpcPacketPoolCount == 0)
        return 0;

    uint32_t slot = g_rpc_packet_index++ % kRpcPacketPoolCount;
    uint32_t addr = kRpcPacketPoolBase + (slot * kRpcPacketSize);
    rpcZeroRdram(rdram, addr, kRpcPacketSize);
    return addr;
}

static uint32_t rpcAllocServerAddr(uint8_t *rdram)
{
    if (kRpcServerPoolCount == 0)
        return 0;

    uint32_t slot = g_rpc_server_index++ % kRpcServerPoolCount;
    uint32_t addr = kRpcServerPoolBase + (slot * kRpcServerStride);
    rpcZeroRdram(rdram, addr, kRpcServerStride);
    return addr;
}

struct IrqHandlerInfo
{
    int id = 0;
    uint32_t cause = 0;
    uint32_t handler = 0;
    uint32_t arg = 0;
    uint32_t gp = 0;
    uint32_t sp = 0;
    bool enabled = true;
    int order = 0;
};

static std::unordered_map<int, IrqHandlerInfo> g_intcHandlers;
static std::unordered_map<int, IrqHandlerInfo> g_dmacHandlers;
static int g_nextIntcHandlerId = 1;
static int g_nextDmacHandlerId = 1;

static int g_intc_head_order = 0;
static int g_intc_tail_order = 1000;
static int g_dmac_head_order = 0;
static int g_dmac_tail_order = 1000;

inline std::string translatePs2Path(const char *ps2Path)
{
    if (!ps2Path || !*ps2Path)
    {
        return {};
    }

    std::string pathStr(ps2Path);
    std::string lower = toLowerAscii(pathStr);

    auto resolveWithBase = [&](const std::filesystem::path &base, const std::string &suffix) -> std::string
    {
        const std::string normalizedSuffix = normalizePs2PathSuffix(suffix);
        std::filesystem::path resolved = base;
        if (!normalizedSuffix.empty())
        {
            resolved /= std::filesystem::path(normalizedSuffix);
        }
        return resolved.lexically_normal().string();
    };

    if (lower.rfind("host0:", 0) == 0 || lower.rfind("host:", 0) == 0)
    {
        const std::size_t prefixLength = (lower.rfind("host0:", 0) == 0) ? 6 : 5;
        return resolveWithBase(getConfiguredHostRoot(), pathStr.substr(prefixLength));
    }

    if (lower.rfind("cdrom0:", 0) == 0 || lower.rfind("cdrom:", 0) == 0)
    {
        const std::size_t prefixLength = (lower.rfind("cdrom0:", 0) == 0) ? 7 : 6;
        return resolveWithBase(getConfiguredCdRoot(), pathStr.substr(prefixLength));
    }

    if (lower.rfind(kMc0Prefix, 0) == 0)
    {
        const std::size_t prefixLength = sizeof(kMc0Prefix) - 1;
        return resolveWithBase(getConfiguredMcRoot(), pathStr.substr(prefixLength));
    }

    if (!pathStr.empty() && (pathStr.front() == '/' || pathStr.front() == '\\'))
    {
        return resolveWithBase(getConfiguredCdRoot(), pathStr);
    }

    if (pathStr.size() > 1 && pathStr[1] == ':')
    {
        return pathStr;
    }

    return resolveWithBase(getConfiguredCdRoot(), pathStr);
}

static bool localtimeSafe(const std::time_t *t, std::tm *out)
{
#ifdef _WIN32
    return localtime_s(out, t) == 0;
#else
    return localtime_r(t, out) != nullptr;
#endif
}

static void encodePs2Time(std::time_t t, uint8_t out[8])
{
    std::tm tm{};
    if (!localtimeSafe(&t, &tm))
    {
        std::memset(out, 0, 8);
        return;
    }

    uint16_t year = static_cast<uint16_t>(tm.tm_year + 1900);
    out[0] = 0;
    out[1] = static_cast<uint8_t>(tm.tm_sec);
    out[2] = static_cast<uint8_t>(tm.tm_min);
    out[3] = static_cast<uint8_t>(tm.tm_hour);
    out[4] = static_cast<uint8_t>(tm.tm_mday);
    out[5] = static_cast<uint8_t>(tm.tm_mon + 1);
    out[6] = static_cast<uint8_t>(year & 0xFF);
    out[7] = static_cast<uint8_t>((year >> 8) & 0xFF);
}

static std::time_t fileTimeToTimeT(std::filesystem::file_time_type ft)
{
    auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        ft - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
    return std::chrono::system_clock::to_time_t(sctp);
}

static bool gmtimeSafe(const std::time_t *t, std::tm *out)
{
#ifdef _WIN32
    return gmtime_s(out, t) == 0;
#else
    return gmtime_r(t, out) != nullptr;
#endif
}

static int getTimezoneOffsetMinutes()
{
    std::time_t now = std::time(nullptr);
    std::tm local{};
    std::tm gmt{};
    if (!localtimeSafe(&now, &local) || !gmtimeSafe(&now, &gmt))
        return 0;

    std::time_t localTime = std::mktime(&local);
    std::time_t gmtTime = std::mktime(&gmt);
    if (localTime == static_cast<std::time_t>(-1) || gmtTime == static_cast<std::time_t>(-1))
        return 0;

    double diff = std::difftime(localTime, gmtTime);
    return static_cast<int>(diff / 60.0);
}

static uint32_t packOsdConfig(uint32_t spdifMode, uint32_t screenType, uint32_t videoOutput,
                              uint32_t japLanguage, uint32_t ps1drvConfig, uint32_t version,
                              uint32_t language, int timezoneOffset)
{
    uint32_t raw = 0;
    raw |= (spdifMode & 0x1) << 0;
    raw |= (screenType & 0x3) << 1;
    raw |= (videoOutput & 0x1) << 3;
    raw |= (japLanguage & 0x1) << 4;
    raw |= (ps1drvConfig & 0xFF) << 5;
    raw |= (version & 0x7) << 13;
    raw |= (language & 0x1F) << 16;
    raw |= (static_cast<uint32_t>(timezoneOffset) & 0x7FF) << 21;
    return raw;
}

static int decodeTimezoneOffset(uint32_t raw)
{
    int tz = static_cast<int>((raw >> 21) & 0x7FF);
    if (tz & 0x400)
        tz |= ~0x7FF;
    return tz;
}

static int clampTimezoneOffset(int tz)
{
    if (tz < -1024)
        return -1024;
    if (tz > 1023)
        return 1023;
    return tz;
}

static uint32_t sanitizeOsdConfigRaw(uint32_t raw)
{
    uint32_t spdifMode = raw & 0x1;
    uint32_t screenType = (raw >> 1) & 0x3;
    if (screenType > 2)
        screenType = 0;
    uint32_t videoOutput = (raw >> 3) & 0x1;
    uint32_t japLanguage = (raw >> 4) & 0x1;
    uint32_t ps1drvConfig = (raw >> 5) & 0xFF;
    uint32_t version = (raw >> 13) & 0x7;
    if (version > 2)
        version = 1;
    uint32_t language = (raw >> 16) & 0x1F;
    int tz = clampTimezoneOffset(decodeTimezoneOffset(raw));
    return packOsdConfig(spdifMode, screenType, videoOutput, japLanguage, ps1drvConfig, version, language, tz);
}

static void ensureOsdConfigInitialized()
{
    std::lock_guard<std::mutex> lock(g_osd_mutex);
    if (g_osd_config_initialized)
        return;

    int tz = clampTimezoneOffset(getTimezoneOffsetMinutes());
    uint32_t spdifMode = 1;   // disabled
    uint32_t screenType = 0;  // 4:3
    uint32_t videoOutput = 0; // RGB
    uint32_t japLanguage = 1; // non-japanese
    uint32_t ps1drvConfig = 0;
    uint32_t version = 1;  // OSD2
    uint32_t language = 1; // English
    g_osd_config_raw = packOsdConfig(spdifMode, screenType, videoOutput, japLanguage, ps1drvConfig, version, language, tz);
    g_osd_config_initialized = true;
}

static uint32_t allocTlsAddr(uint8_t *rdram)
{
    if (!rdram || kTlsPoolCount == 0)
        return 0;

    std::lock_guard<std::mutex> lock(g_tls_mutex);
    uint32_t slot = g_tls_index++ % kTlsPoolCount;
    uint32_t addr = kTlsPoolBase + (slot * kTlsBlockSize);
    rpcZeroRdram(rdram, addr, kTlsBlockSize);
    return addr;
}

static uint32_t allocBootModeAddr(uint8_t *rdram, size_t bytes)
{
    if (!rdram)
        return 0;

    size_t aligned = (bytes + 15u) & ~15u;
    if (g_bootmode_pool_offset + aligned > kBootModePoolBytes)
        return 0;

    uint32_t addr = kBootModePoolBase + g_bootmode_pool_offset;
    g_bootmode_pool_offset += static_cast<uint32_t>(aligned);
    rpcZeroRdram(rdram, addr, aligned);
    return addr;
}

static uint32_t createBootModeEntry(uint8_t *rdram, uint8_t id, uint16_t value, uint8_t lenField, const uint32_t *data, uint8_t dataCount)
{
    uint8_t allocCount = (dataCount == 0) ? 1 : dataCount;
    size_t bytes = static_cast<size_t>(1 + allocCount) * sizeof(uint32_t);
    uint32_t addr = allocBootModeAddr(rdram, bytes);
    if (!addr)
        return 0;

    uint32_t header = (static_cast<uint32_t>(lenField) << 24) |
                      (static_cast<uint32_t>(id) << 16) |
                      (static_cast<uint32_t>(value) & 0xFFFFu);

    uint32_t *dst = reinterpret_cast<uint32_t *>(getMemPtr(rdram, addr));
    if (!dst)
        return 0;

    dst[0] = header;
    for (uint8_t i = 0; i < allocCount; ++i)
    {
        dst[1 + i] = (data && i < dataCount) ? data[i] : 0;
    }

    return addr;
}

static void ensureBootModeTable(uint8_t *rdram)
{
    std::lock_guard<std::mutex> lock(g_bootmode_mutex);
    if (g_bootmode_initialized)
        return;

    g_bootmode_pool_offset = 0;
    g_bootmode_addresses.clear();

    const uint32_t boot3Data[1] = {0};
    const uint32_t boot5Data[1] = {0};

    g_bootmode_addresses[1] = createBootModeEntry(rdram, 1, 0, 0, nullptr, 0);
    g_bootmode_addresses[3] = createBootModeEntry(rdram, 3, 0, 1, boot3Data, 1);
    g_bootmode_addresses[4] = createBootModeEntry(rdram, 4, 0, 0, nullptr, 0);
    g_bootmode_addresses[5] = createBootModeEntry(rdram, 5, 0, 1, boot5Data, 1);
    g_bootmode_addresses[6] = createBootModeEntry(rdram, 6, 0, 0, nullptr, 0);
    g_bootmode_addresses[7] = createBootModeEntry(rdram, 7, 0, 0, nullptr, 0);

    g_bootmode_initialized = true;
}

