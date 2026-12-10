#include "../../vblank_music_diag.h"
#include <cstdio>
#include <cstdlib>
#include "Common.h"
#include "Thread.h"
#include "Interrupt.h"
#include "../../ps2_guest_sched.h"
#include "../../parent_context_lifecycle.h"
#include "source_instruction_access.hpp"

bool ps2GsProducerPacePending() noexcept;
void ps2GsWaitProducerPace();

// Called only at runtime admission/yield boundaries, never from generated code.
bool reoCurrentGuestThreadTerminated() noexcept
{
    const auto info = lookupThreadInfo(g_currentThreadId);
    return info && info->terminated.load(std::memory_order_acquire);
}

namespace ps2_sched
{
    // Heartbeat diagnostics: live guest context of each running guest thread.
    extern std::atomic<R5900Context *> g_threadCtx[256];
}

namespace
{
    // REO_THREAD_LOG: wake/resume/suspend/sleep operations on threads 4..8 (CRI servers, D34).
    void logThreadOp(const char *op, int target, int status, int wakeups, int suspends, uint32_t ra)
    {
        static const bool s_log = std::getenv("REO_THREAD_LOG") != nullptr;
        static std::atomic<int> s_n{0};
        if (!s_log || target < 7 || target > 7 || s_n.fetch_add(1) > 20000)
            return;
        std::fprintf(stderr, "[THOP] %s by %d: t%d status=%d wake=%d susp=%d ra=0x%x vsync=%llu\n", op,
                     g_currentThreadId, target, status, wakeups, suspends, ra,
                     static_cast<unsigned long long>(ps2_syscalls::GetCurrentVSyncTick()));
    }

    // EE kernel rescheduling on WakeupThread/ResumeThread/ChangeThreadPriority: when the
    // call leaves a thread of strictly higher priority ready, it runs before the caller
    // continues; by default the runtime switches only at the caller's next preemption
    // point. Opt-in (REO_IMMEDIATE_SWITCH=1): the M1 checkpoint does not need it once
    // WakeupThread releases WAITSUSPEND sleepers (D34), so it stays off until validated.
    void switchIfOutranked(PS2Runtime *runtime, int target, bool targetReady)
    {
        static const bool s_on = std::getenv("REO_IMMEDIATE_SWITCH") != nullptr;
        const int self = ps2_sched::currentThread();
        if (!s_on || !targetReady || !runtime || self < 0 || !ps2_sched::outranks(target, self))
            return;
        ps2_sched::awaitQueued(target, 20000);
        PS2Runtime::GuestExecutionReleaseScope yieldCpu(runtime);
    }
}

namespace ps2_syscalls
{
    static void applySuspendStatusLocked(ThreadInfo &info)
    {
        if (info.waitType != TSW_NONE)
        {
            info.status = THS_WAITSUSPEND;
        }
        else
        {
            info.status = THS_SUSPEND;
        }
    }

    static void runExitHandlersForThread(int tid, uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        if (!runtime || !ctx)
            return;

        std::vector<ExitHandlerEntry> handlers;
        {
            std::lock_guard<std::mutex> lock(g_exit_handler_mutex);
            auto it = g_exit_handlers.find(tid);
            if (it == g_exit_handlers.end())
                return;
            handlers = std::move(it->second);
            g_exit_handlers.erase(it);
        }

        for (const auto &handler : handlers)
        {
            if (!handler.func)
                continue;
            try
            {
                rpcInvokeFunction(rdram, ctx, runtime, handler.func, handler.arg, 0, 0, 0, nullptr);
            }
            catch (const ThreadExitException &)
            {
                // ignore
            }
            catch (const reo_parent_natural::OwnedSourceFailure &)
            {
                runtime->requestStop();return;
            }
            catch (const std::exception &)
            {
            }
        }
    }

    void FlushCache(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, KE_OK);
    }

    void iFlushCache(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        FlushCache(rdram, ctx, runtime);
    }

    void EnableCache(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, KE_OK);
    }

    void DisableCache(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, KE_OK);
    }

    void ResetEE(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        // SLUS-20765 never calls ResetEE (stub 0x114210 has no callers): arriving here means a
        // bad indirect jump. Log who got here (first few times).
        static std::atomic<int> s_resets{0};
        const int nreset = s_resets.fetch_add(1);
        if (nreset < 8)
        {
            const uint32_t sp = getRegU32(ctx, 29);
            std::fprintf(stderr, "[ResetEE] #%d tid=%d pc=0x%x ra=0x%x sp=0x%x a0=0x%x v0=0x%x t9=0x%x\n", nreset, g_currentThreadId,
                         ctx->pc, getRegU32(ctx, 31), sp, getRegU32(ctx, 4), getRegU32(ctx, 2), getRegU32(ctx, 25));
            if (const uint8_t *st = getConstMemPtr(rdram, sp))
            {
                std::fprintf(stderr, "[ResetEE]   stack:");
                for (int i = 0; i < 32; ++i)
                {
                    uint32_t w = 0;
                    std::memcpy(&w, st + i * 4, 4);
                    std::fprintf(stderr, " %08x", w);
                }
                std::fprintf(stderr, "\n");
            }
        }
        if (nreset < 3)
            std::cerr << "Syscall: ResetEE - requesting runtime stop" << std::endl;
        // runtime->requestStop();
        setReturnS32(ctx, KE_OK);
    }

    void SetMemoryMode(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, KE_OK);
    }

    void InitThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        // This is a common ps2sdk helper that some games link against.
        setReturnS32(ctx, 1);
    }

    void CreateThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        uint32_t paramAddr = getRegU32(ctx, 4); // $a0 points to ThreadParam
        if (paramAddr == 0u)
        {
            std::cerr << "CreateThread error: null ThreadParam pointer" << std::endl;
            setReturnS32(ctx, KE_ERROR);
            return;
        }

        const uint32_t *param = reinterpret_cast<const uint32_t *>(getConstMemPtr(rdram, paramAddr));

        if (!param)
        {
            std::cerr << "CreateThread error: invalid ThreadParam address 0x" << std::hex << paramAddr << std::dec << std::endl;
            setReturnS32(ctx, KE_ERROR);
            return;
        }

        auto info = std::make_shared<ThreadInfo>();
        info->attr = param[0];
        info->entry = param[1];
        info->stack = param[2];
        info->stackSize = param[3];

        auto looksLikeGuestPtr = [](uint32_t v) -> bool
        {
            if (v == 0)
            {
                return true;
            }
            const uint32_t norm = v & 0x1FFFFFFFu;
            return norm < PS2_RAM_SIZE && norm >= 0x10000u;
        };

        auto looksLikePriority = [](uint32_t v) -> bool
        {
            // Typical EE priorities are very small integers (1..127).
            return v <= 0x400u;
        };

        const uint32_t gpA = param[4];
        const uint32_t prioA = param[5];
        const uint32_t gpB = param[5];
        const uint32_t prioB = param[4];

        // Prefer the standard EE layout (gp at +0x10, priority at +0x14),
        // but keep a fallback for callsites that used the swapped decode.
        if (looksLikeGuestPtr(gpA) && looksLikePriority(prioA))
        {
            info->gp = gpA;
            info->priority = prioA;
        }
        else if (looksLikeGuestPtr(gpB) && looksLikePriority(prioB))
        {
            info->gp = gpB;
            info->priority = prioB;
        }
        else
        {
            info->gp = gpA;
            info->priority = prioA;
        }

        info->option = param[6];
        if (info->priority == 0)
        {
            info->priority = 1;
        }
        if (info->priority >= 128)
        {
            info->priority = 127;
        }
        info->currentPriority = static_cast<int>(info->priority);

        int id = 0;
        {
            std::lock_guard<std::mutex> lock(g_thread_map_mutex);
            // Keep IDs in the classic low range used by patched libkernel helpers.
            for (int attempts = 0; attempts < 0xFE; ++attempts)
            {
                if (g_nextThreadId < 2 || g_nextThreadId > 0xFF)
                {
                    g_nextThreadId = 2;
                }

                const int candidate = g_nextThreadId;
                g_nextThreadId = (g_nextThreadId >= 0xFF) ? 2 : (g_nextThreadId + 1);

                if (g_threads.find(candidate) == g_threads.end())
                {
                    id = candidate;
                    break;
                }
            }

            if (id == 0)
            {
                setReturnS32(ctx, KE_ERROR);
                return;
            }

            g_threads[id] = info;
        }
        ps2_sched::setPriority(id, info->currentPriority);

        RUNTIME_LOG("[CreateThread] id=" << id
                                         << " entry=0x" << std::hex << info->entry
                                         << " stack=0x" << info->stack
                                         << " size=0x" << info->stackSize
                                         << " gp=0x" << info->gp
                                         << " prio=" << std::dec << info->priority << std::endl);

        setReturnS32(ctx, id);
    }

    void DeleteThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        int tid = static_cast<int>(getRegU32(ctx, 4)); // $a0
        if (tid == 0)
        {
            setReturnS32(ctx, KE_ILLEGAL_THID);
            return;
        }

        auto info = lookupThreadInfo(tid);
        if (!info)
        {
            setReturnS32(ctx, KE_UNKNOWN_THID);
            return;
        }

        uint32_t autoStackToFree = 0;
        {
            std::lock_guard<std::mutex> lock(info->m);
            if (info->started || info->status != THS_DORMANT)
            {
                setReturnS32(ctx, KE_NOT_DORMANT);
                return;
            }

            if (info->ownsStack && info->stack != 0)
            {
                autoStackToFree = info->stack;
                info->stack = 0;
                info->stackSize = 0;
                info->ownsStack = false;
            }
        }

        {
            std::lock_guard<std::mutex> lock(g_thread_map_mutex);
            g_threads.erase(tid);
        }
        if (std::getenv("REO_THREAD_LOG"))
            std::fprintf(stderr, "[DeleteThread] by %d: thread %d erased (ra=0x%x)\n", g_currentThreadId, tid, getRegU32(ctx, 31));

        {
            std::lock_guard<std::mutex> lock(g_exit_handler_mutex);
            g_exit_handlers.erase(tid);
        }

        if (runtime && autoStackToFree != 0)
        {
            runtime->guestFree(autoStackToFree);
        }

        setReturnS32(ctx, KE_OK);
    }

    void StartThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        int tid = static_cast<int>(getRegU32(ctx, 4)); // $a0 = thread id
        uint32_t arg = getRegU32(ctx, 5);              // $a1 = user arg
        if (tid == 0)
        {
            setReturnS32(ctx, KE_ILLEGAL_THID);
            return;
        }

        auto info = lookupThreadInfo(tid);
        if (!info)
        {
            std::cerr << "StartThread error: unknown thread id " << tid << std::endl;
            setReturnS32(ctx, KE_UNKNOWN_THID);
            return;
        }

        if (!runtime || !runtime->hasFunction(info->entry))
        {
            std::cerr << "[StartThread] entry 0x" << std::hex << info->entry << std::dec << " is not registered" << std::endl;
            setReturnS32(ctx, KE_ERROR);
            return;
        }
        if (runtime->isStopRequested())
        {
            setReturnS32(ctx, KE_ERROR);
            return;
        }

        joinHostThreadById(tid);

        const uint32_t callerSp = getRegU32(ctx, 29);
        const uint32_t callerGp = getRegU32(ctx, 28);

        {
            std::lock_guard<std::mutex> lock(info->m);
            if (info->started || info->status != THS_DORMANT)
            {
                setReturnS32(ctx, KE_NOT_DORMANT);
                return;
            }

            info->started = true;
            info->status = THS_READY;
            info->arg = arg;
            info->terminated = false;
            info->forceRelease = false;
            info->waitType = TSW_NONE;
            info->waitId = 0;
            info->wakeupCount = 0;
            info->suspendCount = 0;
            if (info->stack == 0 && info->stackSize != 0)
            {
                const uint32_t autoStack = runtime->guestMalloc(info->stackSize, 16u);
                if (autoStack != 0)
                {
                    info->stack = autoStack;
                    info->ownsStack = true;
                    RUNTIME_LOG("[StartThread] id=" << tid
                                                    << " auto-stack=0x" << std::hex << autoStack
                                                    << " size=0x" << info->stackSize << std::dec << std::endl);
                }
            }

            if (info->stack != 0 && info->stackSize == 0)
            {
                // Some games leave size zero in the thread param even though a stack
                // buffer is supplied; use a conservative default instead of caller SP.
                info->stackSize = 0x800u;
            }
        }

        g_activeThreads.fetch_add(1, std::memory_order_relaxed);
        try
        {
            std::thread worker([=]() mutable
                               {
            {
                std::string name = "PS2Thread_" + std::to_string(tid);
                ThreadNaming::SetCurrentThreadName(name);
            }
            // The actual context allocation can be retained by its GPU owner
            // after this worker ends; no graphics context is cloned on CPU.
            reo_parent_natural::GuestContextStorage contextStorage(*runtime, tid);
            R5900Context *threadCtx = contextStorage.get();
            struct CtxReg
            {
                int t;
                CtxReg(int t_, R5900Context *c) : t(t_) { if (t >= 0 && t < 256) ps2_sched::g_threadCtx[t].store(c); }
                ~CtxReg() { if (t >= 0 && t < 256) ps2_sched::g_threadCtx[t].store(nullptr); }
            } ctxReg(tid, threadCtx);

            {
                std::lock_guard<std::mutex> lock(info->m);
                info->status = THS_RUN;
            }

            uint32_t threadSp = callerSp;
            if (info->stack)
            {
                const uint32_t stackSize = (info->stackSize != 0) ? info->stackSize : 0x800u;
                threadSp = (info->stack + stackSize) & ~0xFu;
            }
            uint32_t threadGp = info->gp;
            const uint32_t normalizedGp = threadGp & 0x1FFFFFFFu;
            if (threadGp == 0 || normalizedGp < 0x10000u || normalizedGp >= PS2_RAM_SIZE)
            {
                threadGp = callerGp;
            }

            threadCtx->r[29] = _mm_set_epi64x(0,int64_t(int32_t(threadSp)));
            threadCtx->r[28] = _mm_set_epi64x(0,int64_t(int32_t(threadGp)));
            threadCtx->r[4] = _mm_set_epi64x(0,int64_t(int32_t(info->arg)));
            threadCtx->r[31] = _mm_set_epi64x(0,int64_t(int32_t(0)));
            threadCtx->pc = info->entry;

            g_currentThreadId = tid;
            ps2_sched::setCurrentThread(tid);

            RUNTIME_LOG("[StartThread] id=" << tid
                      << " entry=0x" << std::hex << info->entry
                      << " sp=0x" << GPR_U32(threadCtx, 29)
                      << " gp=0x" << GPR_U32(threadCtx, 28)
                      << " arg=0x" << info->arg << std::dec << std::endl);

            bool exited = false;
            try
            {
                uint32_t lastPc = 0xFFFFFFFFu;
                uint32_t samePcCount = 0;
                constexpr uint32_t kSamePcYieldMask = 0x3FFFu;
                constexpr uint32_t kSamePcWarnInterval = 0x20000u;
                uint64_t stepCount = 0u;
                // Hold the CPU across steps; give it up only when blocking or when a
                // higher-priority thread is ready (ps2_guest_sched.h).
                PS2Runtime::GuestExecutionScope guestExecution(runtime);
                reo_source_instrumentation::EntryScope sourceEntry(runtime,threadCtx);

                while (runtime && !runtime->isStopRequested())
                {
                    if (ps2GsProducerPacePending())
                    {
                        // This is between guest steps, after every nested
                        // callback/MMIO frame has unwound and released IO locks.
                        PS2Runtime::GuestExecutionReleaseScope releaseCpu(runtime);
                        ps2GsWaitProducerPace();
                    }
                    if (runtime->isStopRequested()) break;
                    ++stepCount;
                    if (info->terminated.load(std::memory_order_relaxed))
                    {
                        throw ThreadExitException();
                    }

                    waitWhileSuspended(info, runtime);

                    const uint32_t pc = reo_source_instrumentation::readField(*threadCtx,&threadCtx->pc);
                    if (pc == 0u)
                    {
                        break;
                    }

                    if ((stepCount & 0x1FFFFFu) == 0u)
                    {
                        RUNTIME_LOG("[StartThread] id=" << tid
                                  << " heartbeat pc=0x" << std::hex << pc
                                  << " ra=0x" << GPR_U32(threadCtx, 31)
                                  << " sp=0x" << GPR_U32(threadCtx, 29)
                                  << " gp=0x" << GPR_U32(threadCtx, 28)
                                  << std::dec << std::endl);
                    }

                    if (pc == lastPc)
                    {
                        ++samePcCount;
                        if ((samePcCount & kSamePcYieldMask) == 0u)
                        {
                            std::this_thread::yield();
                        }
                        if ((samePcCount % kSamePcWarnInterval) == 0u)
                        {
                            RUNTIME_LOG("[StartThread] id=" << tid
                                      << " spinning at pc=0x" << std::hex << pc
                                      << " ra=0x" << GPR_U32(threadCtx, 31)
                                      << std::dec << std::endl);
                        }
                    }
                    else
                    {
                        samePcCount = 0;
                        lastPc = pc;
                    }

                    PS2Runtime::RecompiledFunction step = runtime->lookupFunction(pc);
                    if (!step)
                    {
                        std::cerr << "[StartThread] id=" << tid << " missing function for pc=0x"
                                  << std::hex << pc << std::dec << std::endl;
                        throw ThreadExitException();
                    }
                    if (ps2_sched::mustYield(tid))
                    {
                        PS2Runtime::GuestExecutionReleaseScope yieldCpu(runtime);
                    }
                    step(rdram, threadCtx, runtime);
                }
            }
            catch (const ThreadExitException &)
            {
                exited = true;
            }
            catch (const reo_parent_natural::OwnedSourceFailure &e)
            {
                runtime->requestStop();exited=true;std::cerr << "[StartThread] owned source failure: " << e.what() << std::endl;
            }
            catch (const std::exception &e)
            {
                std::cerr << "[StartThread] id=" << tid << " exception: " << e.what() << std::endl;
            }

            if (!exited)
            {
                RUNTIME_LOG("[StartThread] id=" << tid << " returned (pc=0x"
                          << std::hex << threadCtx->pc << std::dec << ")" << std::endl);
            }

            // Global shutdown must unwind host scopes, not start more guest
            // callbacks after the coordinator has cancelled their resources.
            if (runtime && !runtime->isStopRequested())
                runExitHandlersForThread(tid, rdram, threadCtx, runtime);
            ps2_sched::forget(tid);

            uint32_t detachedAutoStack = 0;
            {
                std::lock_guard<std::mutex> lock(info->m);
                info->started = false;
                info->status = THS_DORMANT;
                info->waitType = TSW_NONE;
                info->waitId = 0;
                info->wakeupCount = 0;
                info->suspendCount = 0;
                info->forceRelease = false;
                info->terminated = false;
            }

            bool stillRegistered = false;
            {
                std::lock_guard<std::mutex> lock(g_thread_map_mutex);
                stillRegistered = (g_threads.find(tid) != g_threads.end());
            }
            if (!stillRegistered)
            {
                // ExitDeleteThread removes the record immediately; reclaim auto stack here.
                std::lock_guard<std::mutex> lock(info->m);
                if (info->ownsStack && info->stack != 0)
                {
                    detachedAutoStack = info->stack;
                    info->stack = 0;
                    info->stackSize = 0;
                    info->ownsStack = false;
                }
            }

            if (detachedAutoStack != 0 && runtime)
            {
                runtime->guestFree(detachedAutoStack);
            }

            // Notify anybody waiting for termination (like TerminateThread)
            info->cv.notify_all();

            g_activeThreads.fetch_sub(1, std::memory_order_relaxed); });
            registerHostThread(tid, std::move(worker));
        }
        catch (const std::exception &e)
        {
            std::cerr << "[StartThread] failed to spawn host thread for tid=" << tid << ": " << e.what() << std::endl;
            g_activeThreads.fetch_sub(1, std::memory_order_relaxed);
            std::lock_guard<std::mutex> lock(info->m);
            info->started = false;
            info->status = THS_DORMANT;
            info->waitType = TSW_NONE;
            info->waitId = 0;
            info->wakeupCount = 0;
            info->suspendCount = 0;
            info->forceRelease = false;
            info->terminated = false;
            setReturnS32(ctx, KE_ERROR);
            return;
        }

        setReturnS32(ctx, KE_OK);
    }

    void ExitThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        runExitHandlersForThread(g_currentThreadId, rdram, ctx, runtime);
        auto info = ensureCurrentThreadInfo(ctx);
        if (info)
        {
            std::lock_guard<std::mutex> lock(info->m);
            info->terminated = true;
            info->forceRelease = true;
            info->waitType = TSW_NONE;
            info->waitId = 0;
            info->wakeupCount = 0;
        }
        if (info)
        {
            info->cv.notify_all();
        }
        throw ThreadExitException();
    }

    void ExitDeleteThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        int tid = g_currentThreadId;
        runExitHandlersForThread(tid, rdram, ctx, runtime);
        auto info = ensureCurrentThreadInfo(ctx);
        if (info)
        {
            std::lock_guard<std::mutex> lock(info->m);
            info->terminated = true;
            info->forceRelease = true;
            info->waitType = TSW_NONE;
            info->waitId = 0;
            info->wakeupCount = 0;
        }
        if (info)
        {
            info->cv.notify_all();
        }
        {
            std::lock_guard<std::mutex> lock(g_thread_map_mutex);
            g_threads.erase(tid);
        }
        if (std::getenv("REO_THREAD_LOG"))
            std::fprintf(stderr, "[ExitDeleteThread] thread %d erased (pc=0x%x ra=0x%x)\n", tid, ctx->pc, getRegU32(ctx, 31));
        throw ThreadExitException();
    }

    void TerminateThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        int tid = static_cast<int>(getRegU32(ctx, 4));
        if (tid == 0)
            tid = g_currentThreadId;

        auto info = (tid == g_currentThreadId) ? ensureCurrentThreadInfo(ctx) : lookupThreadInfo(tid);
        if (!info)
        {
            setReturnS32(ctx, KE_UNKNOWN_THID);
            return;
        }

        int waitType = TSW_NONE;
        int waitId = 0;
        {
            std::lock_guard<std::mutex> lock(info->m);
            if (info->status == THS_DORMANT)
            {
                setReturnS32(ctx, KE_DORMANT);
                return;
            }
            info->terminated = true;
            info->forceRelease = true;
            waitType = info->waitType;
            waitId = info->waitId;
        }
        info->cv.notify_all();

        // Resource waits sleep on their own condition variable. Synchronize with
        // its mutex so termination cannot be lost between checking and sleeping.
        if (waitType == TSW_SEMA)
        {
            if (auto sema = lookupSemaInfo(waitId))
            {
                std::lock_guard<std::mutex> lock(sema->m);
                sema->cv.notify_all();
            }
        }
        else if (waitType == TSW_EVENT)
        {
            if (auto eventFlag = lookupEventFlagInfo(waitId))
            {
                std::lock_guard<std::mutex> lock(eventFlag->m);
                eventFlag->cv.notify_all();
            }
        }

        if (tid == g_currentThreadId)
        {
            runExitHandlersForThread(tid, rdram, ctx, runtime);
            throw ThreadExitException();
        }
        else
        {
            // Block until the target thread actually finishes unwinding and becomes dormant
            std::unique_lock<std::mutex> lock(info->m);
            waitReleasingGuest(runtime, lock, info->cv, [&]()
                               { return !info->started && info->status == THS_DORMANT; });
        }

        setReturnS32(ctx, KE_OK);
    }

    void SuspendThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        int tid = static_cast<int>(getRegU32(ctx, 4));
        if (tid == 0)
            tid = g_currentThreadId;

        auto info = (tid == g_currentThreadId) ? ensureCurrentThreadInfo(ctx) : lookupThreadInfo(tid);
        if (!info)
        {
            setReturnS32(ctx, KE_UNKNOWN_THID);
            return;
        }

        {
            std::lock_guard<std::mutex> lock(info->m);
            if (info->status == THS_DORMANT)
            {
                setReturnS32(ctx, KE_DORMANT);
                return;
            }
            info->suspendCount++;
            applySuspendStatusLocked(*info);
            logThreadOp("Suspend", tid, info->status, info->wakeupCount, info->suspendCount, getRegU32(ctx, 31));
        }
        ps2_sched::setSuspended(tid, true);
        info->cv.notify_all();

        if (tid == g_currentThreadId)
        {
            std::unique_lock<std::mutex> lock(info->m);
            waitReleasingGuest(runtime, lock, info->cv, [&]()
                               { return info->suspendCount == 0 || info->terminated.load(); });
            if (info->terminated.load())
            {
                throw ThreadExitException();
            }
            info->status = THS_RUN;
        }

        setReturnS32(ctx, tid); // EE kernel returns the thread id (Play! PS2OS.cpp)
    }

    void ResumeThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        bool resumedReady = false;
        int tid = static_cast<int>(getRegU32(ctx, 4));
        if (tid == 0)
            tid = g_currentThreadId;

        auto info = (tid == g_currentThreadId) ? ensureCurrentThreadInfo(ctx) : lookupThreadInfo(tid);
        if (!info)
        {
            setReturnS32(ctx, KE_UNKNOWN_THID);
            return;
        }

        {
            std::lock_guard<std::mutex> lock(info->m);
            if (info->status == THS_DORMANT)
            {
                setReturnS32(ctx, KE_DORMANT);
                return;
            }
            if (info->suspendCount <= 0)
            {
                setReturnS32(ctx, KE_NOT_SUSPEND);
                return;
            }
            info->suspendCount--;
            if (info->suspendCount == 0)
            {
                ps2_sched::setSuspended(tid, false);
                if (info->waitType != TSW_NONE)
                {
                    info->status = THS_WAIT;
                }
                else
                {
                    info->status = (tid == g_currentThreadId) ? THS_RUN : THS_READY;
                }
            }
            resumedReady = info->status == THS_READY;
            logThreadOp("Resume", tid, info->status, info->wakeupCount, info->suspendCount, getRegU32(ctx, 31));
        }
        info->cv.notify_all();
        setReturnS32(ctx, tid); // EE kernel returns the thread id (Play! PS2OS.cpp)
        switchIfOutranked(runtime, tid, resumedReady);
    }

    void GetThreadId(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
    reo_source_instrumentation::EntryScope reo_source_entry(runtime,ctx);
    reo_parent_natural::NativeInvocationScope reo_native_event(runtime,ctx,reo_parent_natural::NativeRoutine::GetThreadId,reo_source_instrumentation::selectedTarget(rdram));
        setReturnS32(ctx, g_currentThreadId);
    }

    void ReferThreadStatus(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        int tid = static_cast<int>(getRegU32(ctx, 4));
        uint32_t statusAddr = getRegU32(ctx, 5);

        if (tid == 0) // TH_SELF
        {
            tid = g_currentThreadId;
        }

        auto info = (tid == g_currentThreadId) ? ensureCurrentThreadInfo(ctx) : lookupThreadInfo(tid);
        if (!info)
        {
            setReturnS32(ctx, KE_UNKNOWN_THID);
            return;
        }

        ee_thread_status_t *status = reinterpret_cast<ee_thread_status_t *>(getMemPtr(rdram, statusAddr));
        if (!status)
        {
            setReturnS32(ctx, KE_ERROR);
            return;
        }

        std::lock_guard<std::mutex> lock(info->m);
        status->status = info->status;
        status->func = info->entry;
        status->stack = info->stack;
        status->stack_size = info->stackSize;
        status->gp_reg = info->gp;
        status->initial_priority = info->priority;
        status->current_priority = info->currentPriority;
        status->attr = info->attr;
        status->option = info->option;
        status->waitType = info->waitType;
        status->waitId = info->waitId;
        status->wakeupCount = info->wakeupCount;
        if(ps2_vblank_music_diag::watchedThread(tid)) ps2_vblank_music_diag::note(ps2_vblank_music_diag::Kind::ThreadStatus,tid,getRegU32(ctx,31),info->status,info->wakeupCount,info->waitType);
        setReturnS32(ctx, KE_OK);
    }

    void iReferThreadStatus(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ReferThreadStatus(rdram, ctx, runtime);
    }

    void SleepThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        auto info = ensureCurrentThreadInfo(ctx);
        if (!info)
        {
            setReturnS32(ctx, KE_UNKNOWN_THID);
            return;
        }

        throwIfTerminated(info);

        int ret = 0;
        std::unique_lock<std::mutex> lock(info->m);
        logThreadOp("Sleep", g_currentThreadId, info->status, info->wakeupCount, info->suspendCount, getRegU32(ctx, 31));
        if(ps2_vblank_music_diag::watchedThread(g_currentThreadId)) ps2_vblank_music_diag::note(ps2_vblank_music_diag::Kind::SleepEnter,g_currentThreadId,getRegU32(ctx,31),info->status,info->wakeupCount,info->waitType);

        if (info->wakeupCount > 0)
        {
            info->wakeupCount--;
            info->status = THS_RUN;
            info->waitType = TSW_NONE;
            info->waitId = 0;
            ret = 0;
        }
        else
        {
            static std::atomic<uint32_t> s_sleepBlockLogs{0};
            const uint32_t sleepBlockLog = s_sleepBlockLogs.fetch_add(1, std::memory_order_relaxed);
            if (sleepBlockLog < 256u)
            {
                RUNTIME_LOG("[SleepThread:block] tid=" << g_currentThreadId
                                                       << " pc=0x" << std::hex << ctx->pc
                                                       << " ra=0x" << getRegU32(ctx, 31)
                                                       << std::dec << std::endl);
            }

            info->status = THS_WAIT;
            info->waitType = TSW_SLEEP;
            info->waitId = 0;
            info->forceRelease = false;

            waitReleasingGuest(runtime, lock, info->cv, [&]()
                               { return info->wakeupCount > 0 || info->forceRelease.load() || info->terminated.load(); });

            if (info->terminated.load())
            {
                throw ThreadExitException();
            }

            info->status = THS_RUN;
            info->waitType = TSW_NONE;
            info->waitId = 0;

            if (info->forceRelease.load())
            {
                info->forceRelease = false;
                ret = KE_RELEASE_WAIT;
            }
            else
            {
                if (info->wakeupCount > 0)
                    info->wakeupCount--;
                ret = 0;
            }
        }

        static std::atomic<uint32_t> s_sleepWakeLogs{0};
        const uint32_t sleepWakeLog = s_sleepWakeLogs.fetch_add(1, std::memory_order_relaxed);
        if (sleepWakeLog < 256u)
        {
            RUNTIME_LOG("[SleepThread:wake] tid=" << g_currentThreadId
                                                  << " ret=" << ret
                                                  << " wakeupCount=" << info->wakeupCount
                                                  << std::endl);
        }

        if(ps2_vblank_music_diag::watchedThread(g_currentThreadId)) ps2_vblank_music_diag::note(ps2_vblank_music_diag::Kind::SleepResolved,g_currentThreadId,getRegU32(ctx,31),ret,info->wakeupCount,info->status);
        lock.unlock();
        waitWhileSuspended(info, runtime);
        if(ps2_vblank_music_diag::watchedThread(g_currentThreadId)) ps2_vblank_music_diag::note(ps2_vblank_music_diag::Kind::SleepReturn,g_currentThreadId,getRegU32(ctx,31),ret);
        setReturnS32(ctx, ret);
    }

    void WakeupThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        int tid = static_cast<int>(getRegU32(ctx, 4));
        if (tid == 0)
        {
            setReturnS32(ctx, KE_ILLEGAL_THID);
            return;
        }
        if (tid == g_currentThreadId)
        {
            setReturnS32(ctx, KE_ILLEGAL_THID);
            return;
        }

        auto info = lookupThreadInfo(tid);
        if (!info)
        {
            setReturnS32(ctx, KE_UNKNOWN_THID);
            return;
        }

        int newWakeupCount = 0;
        int statusAfter = THS_DORMANT;
        {
            std::lock_guard<std::mutex> lock(info->m);
            if (info->status == THS_DORMANT)
            {
                setReturnS32(ctx, KE_DORMANT);
                return;
            }
            // A sleeping thread that is also suspended (WAITSUSPEND) has its sleep released
            // too and stays SUSPEND (EE kernel); queueing a wakeup count instead made its
            // next SleepThread return at once (CRI server handshake, D34).
            if ((info->status == THS_WAIT || info->status == THS_WAITSUSPEND) && info->waitType == TSW_SLEEP)
            {
                if (info->suspendCount > 0)
                {
                    info->status = THS_SUSPEND;
                }
                else
                {
                    info->status = THS_READY;
                }
                info->waitType = TSW_NONE;
                info->waitId = 0;
                info->wakeupCount++;
                info->cv.notify_one();
            }
            else
            {
                info->wakeupCount++;
            }
            newWakeupCount = info->wakeupCount;
            statusAfter = info->status;
            logThreadOp("Wakeup", tid, info->status, info->wakeupCount, info->suspendCount, getRegU32(ctx, 31));
        }

        static std::atomic<uint32_t> s_wakeupLogs{0};
        const uint32_t wakeupLog = s_wakeupLogs.fetch_add(1, std::memory_order_relaxed);
        if (wakeupLog < 256u)
        {
            RUNTIME_LOG("[WakeupThread] tid=" << g_currentThreadId
                                              << " target=" << tid
                                              << " status=" << statusAfter
                                              << " wakeupCount=" << newWakeupCount
                                              << std::endl);
        }
        // EE WakeupThread/iWakeupThread return the target id on success. The
        // original CRI handshake (0x12BF98) compares this id before clearing
        // its main-thread service request at 0x21049C.
        setReturnS32(ctx, tid);
        if(ps2_vblank_music_diag::watchedThread(tid)) ps2_vblank_music_diag::note(ps2_vblank_music_diag::Kind::Wake,tid,getRegU32(ctx,31),statusAfter,newWakeupCount);
        switchIfOutranked(runtime, tid, statusAfter == THS_READY);
    }

    void iWakeupThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        WakeupThread(rdram, ctx, runtime);
    }

    void CancelWakeupThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        int tid = static_cast<int>(getRegU32(ctx, 4));
        if (tid == 0)
            tid = g_currentThreadId;

        auto info = (tid == g_currentThreadId) ? ensureCurrentThreadInfo(ctx) : lookupThreadInfo(tid);
        if (!info)
        {
            setReturnS32(ctx, KE_UNKNOWN_THID);
            return;
        }

        int previous = 0;
        {
            std::lock_guard<std::mutex> lock(info->m);
            previous = info->wakeupCount;
            info->wakeupCount = 0;
        }
        setReturnS32(ctx, previous);
    }

    void iCancelWakeupThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        int tid = static_cast<int>(getRegU32(ctx, 4));
        if (tid == 0)
        {
            setReturnS32(ctx, KE_ILLEGAL_THID);
            return;
        }

        auto info = lookupThreadInfo(tid);
        if (!info)
        {
            setReturnS32(ctx, KE_UNKNOWN_THID);
            return;
        }

        int previous = 0;
        {
            std::lock_guard<std::mutex> lock(info->m);
            previous = info->wakeupCount;
            info->wakeupCount = 0;
        }
        setReturnS32(ctx, previous);
    }

    void ChangeThreadPriority(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        bool priorityTargetReady = false;
        int tid = static_cast<int>(getRegU32(ctx, 4));
        int newPrio = static_cast<int>(getRegU32(ctx, 5));
        int oldPrio = 0;

        if (tid == 0)
            tid = g_currentThreadId;

        auto info = (tid == g_currentThreadId) ? ensureCurrentThreadInfo(ctx) : lookupThreadInfo(tid);
        static const bool s_logErr = std::getenv("REO_THREAD_LOG") != nullptr;
        if (!info)
        {
            if (s_logErr)
                std::fprintf(stderr, "[ChangeThreadPriority] by %d: thread %d -> %d FAILED unknown thid (ra=0x%x)\n",
                             g_currentThreadId, tid, newPrio, getRegU32(ctx, 31));
            setReturnS32(ctx, KE_UNKNOWN_THID);
            return;
        }

        {
            std::lock_guard<std::mutex> lock(info->m);
            if (info->status == THS_DORMANT)
            {
                if (s_logErr)
                    std::fprintf(stderr, "[ChangeThreadPriority] by %d: thread %d -> %d FAILED dormant (ra=0x%x)\n",
                                 g_currentThreadId, tid, newPrio, getRegU32(ctx, 31));
                setReturnS32(ctx, KE_DORMANT);
                return;
            }

            if (newPrio == 0)
            {
                newPrio = (info->currentPriority > 0) ? info->currentPriority : 1;
            }
            if (newPrio <= 0 || newPrio >= 128)
            {
                setReturnS32(ctx, KE_ILLEGAL_PRIORITY);
                return;
            }

            oldPrio = info->currentPriority;
            info->currentPriority = newPrio;
            priorityTargetReady = info->status == THS_READY;
        }
        ps2_sched::setPriority(tid, newPrio);
        {
            static const bool s_log = std::getenv("REO_THREAD_LOG") != nullptr;
            static std::atomic<int> s_count{0};
            // Cross-thread changes always; self-changes (CRI's priority "lock") capped.
            if (s_log && (tid != g_currentThreadId || s_count.fetch_add(1) < 100))
                std::fprintf(stderr, "[ChangeThreadPriority] by %d: thread %d %d -> %d (ra=0x%x)\n", g_currentThreadId, tid,
                             oldPrio, newPrio, getRegU32(ctx, 31));
        }

        setReturnS32(ctx, oldPrio);
        switchIfOutranked(runtime, tid, priorityTargetReady);
    }

    void iChangeThreadPriority(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ChangeThreadPriority(rdram, ctx, runtime);
    }

    void RotateThreadReadyQueue(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        static int logCount = 0;
        int prio = static_cast<int>(getRegU32(ctx, 4));
        if (prio == 0)
        {
            auto current = ensureCurrentThreadInfo(ctx);
            if (current)
            {
                std::lock_guard<std::mutex> lock(current->m);
                prio = (current->currentPriority > 0) ? current->currentPriority : 1;
            }
        }
        if (logCount < 16)
        {
            RUNTIME_LOG("[RotateThreadReadyQueue] prio=" << prio);
            ++logCount;
        }
        if (prio <= 0 || prio >= 128)
        {
            setReturnS32(ctx, KE_ILLEGAL_PRIORITY);
            return;
        }

        std::this_thread::yield();

        setReturnS32(ctx, KE_OK);
    }

    void iRotateThreadReadyQueue(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        RotateThreadReadyQueue(rdram, ctx, runtime);
    }

    void ReleaseWaitThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        int tid = static_cast<int>(getRegU32(ctx, 4));
        if (tid == 0 || tid == g_currentThreadId)
        {
            setReturnS32(ctx, KE_ILLEGAL_THID);
            return;
        }

        auto info = lookupThreadInfo(tid);
        if (!info)
        {
            setReturnS32(ctx, KE_UNKNOWN_THID);
            return;
        }

        bool wasWaiting = false;
        int waitType = 0;
        int waitId = 0;

        {
            std::lock_guard<std::mutex> lock(info->m);
            if (info->status == THS_WAIT || info->status == THS_WAITSUSPEND)
            {
                wasWaiting = true;
                waitType = info->waitType;
                waitId = info->waitId;
                info->forceRelease = true;
                info->waitType = TSW_NONE;
                info->waitId = 0;
                if (info->suspendCount > 0)
                {
                    info->status = THS_SUSPEND;
                }
                else
                {
                    info->status = THS_READY;
                }
            }
        }

        if (!wasWaiting)
        {
            setReturnS32(ctx, KE_NOT_WAIT);
            return;
        }

        info->cv.notify_all();

        if (waitType == TSW_SEMA)
        {
            auto sema = lookupSemaInfo(waitId);
            if (sema)
            {
                sema->cv.notify_all();
            }
        }
        else if (waitType == TSW_EVENT)
        {
            auto eventFlag = lookupEventFlagInfo(waitId);
            if (eventFlag)
            {
                eventFlag->cv.notify_all();
            }
        }
        setReturnS32(ctx, KE_OK);
    }

    void iReleaseWaitThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ReleaseWaitThread(rdram, ctx, runtime);
    }
}
