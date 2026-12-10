#pragma once
#include "parent_natural_runtime.h"
#include "ps2_guest_sched.h"
#include <atomic>
#include <map>
#include <memory>
#include <thread>

uint32_t ps2ActualGuestExecutionDepth(PS2Runtime*) noexcept;

namespace reo_parent_natural {
// Optional private observer; no public R5900Context or runtime layout changes.
class ContextLifetimeTarget {
public:
    virtual ~ContextLifetimeTarget() = default;
    virtual bool retainsActualGuestContextIdentity(const R5900Context&)const noexcept{return false;}
    virtual void observeActualGuestContextEnd(PS2Runtime&, R5900Context&, int32_t) noexcept = 0;
};

namespace context_lifecycle_detail {
struct Storage final {
    PS2Runtime* runtime;
    int32_t task;
    std::thread::id hostThread;
    std::shared_ptr<R5900Context> context;
    bool embedded = false,irqIssued = false;
    std::atomic<bool> ended{false};
    Storage(PS2Runtime& actualRuntime, int32_t actualTask)
        : runtime(&actualRuntime), task(actualTask), hostThread(std::this_thread::get_id()),
          context(std::make_shared<R5900Context>()) {
        // This is a fresh CPU context, never an opaque context copied from a
        // different task. Preserve the runtime's original hardware constant.
        context->vu0_vf[0] = _mm_set_ps(1.0f, 0.0f, 0.0f, 0.0f);
    }
    explicit Storage(PS2Runtime& actualRuntime)
        : runtime(&actualRuntime), task(-1),
          context(&actualRuntime.cpu(), [](R5900Context*){}), embedded(true) {}
};
inline std::mutex storageMutex;
inline std::map<R5900Context*, std::weak_ptr<Storage>> storages;
inline std::map<PS2Runtime*, std::shared_ptr<Storage>> primaryStorages;
inline void observeEnding(const std::shared_ptr<Storage>& storage) noexcept {
    storage->ended.store(true, std::memory_order_release);
    try {
        auto target = findActualOwnerTarget(storage->runtime->memory().getRDRAM());
        auto* observer=target?dynamic_cast<ContextLifetimeTarget*>(target.get()):nullptr;
        if(target&&(target->contextIdentity()==storage->context.get()||(observer&&observer->retainsActualGuestContextIdentity(*storage->context)))) {
            if(observer)
                observer->observeActualGuestContextEnd(*storage->runtime, *storage->context, storage->task);
            else if(target->ownsAnySource()) storage->runtime->requestStop();
        }
    } catch(...) { try { storage->runtime->requestStop(); } catch(...) {} }
}
} // namespace context_lifecycle_detail

// Actual Runtime construction/destruction brackets its embedded context. The
// Runtime joins guest/GS workers before finishing this lease and before its
// embedded context is destroyed; the token cannot prolong a destroyed Runtime.
inline void registerActualRuntimeContextStorage(PS2Runtime& runtime) {
    auto storage = std::make_shared<context_lifecycle_detail::Storage>(runtime);
    std::lock_guard<std::mutex> lock(context_lifecycle_detail::storageMutex);
    auto& primary = context_lifecycle_detail::primaryStorages;
    auto& all = context_lifecycle_detail::storages;
    if(primary.count(&runtime) || all.count(&runtime.cpu()))
        throw std::logic_error("Actual primary context was already registered");
    auto inserted = primary.emplace(&runtime, storage);
    try { all.emplace(&runtime.cpu(), storage); }
    catch(...) { primary.erase(inserted.first); throw; }
}
inline void beginActualRuntimeContextStop(PS2Runtime& runtime) noexcept {
    try {
        std::shared_ptr<context_lifecycle_detail::Storage> storage;
        {
            std::lock_guard<std::mutex> lock(context_lifecycle_detail::storageMutex);
            auto found = context_lifecycle_detail::primaryStorages.find(&runtime);
            if(found == context_lifecycle_detail::primaryStorages.end()) return;
            storage = found->second;
        }
        context_lifecycle_detail::observeEnding(storage);
    } catch(...) { try { runtime.requestStop(); } catch(...) {} }
}
inline void finishActualRuntimeContextStopAfterGsJoin(PS2Runtime& runtime) noexcept {
    try {
        std::lock_guard<std::mutex> lock(context_lifecycle_detail::storageMutex);
        auto& primary = context_lifecycle_detail::primaryStorages;
        auto found = primary.find(&runtime);
        if(found == primary.end()) return;
        if(!found->second->ended.load(std::memory_order_acquire)) { runtime.requestStop(); return; }
        auto& all = context_lifecycle_detail::storages;
        auto context = all.find(&runtime.cpu());
        if(context != all.end() && context->second.lock() == found->second) all.erase(context);
        primary.erase(found);
    } catch(...) { try { runtime.requestStop(); } catch(...) {} }
}

// Owns the genuine context allocated by a host-backed guest worker. A later
// ColdSource lifetime can retain this same allocation through GPU retirement.
// There is no constructor accepting another context or its shadow bytes.
class IrqInitializer;
class GuestContextStorage final {
    friend class IrqInitializer;
    std::shared_ptr<context_lifecycle_detail::Storage> storage_;
    // Only the actual DMAC initializer issuer can create this task0-capable
    // storage. The ordinary guest-worker constructor still requires task>=1.
    GuestContextStorage(PS2Runtime& runtime,int32_t task,IrqInitializer*)
      :storage_(std::make_shared<context_lifecycle_detail::Storage>(runtime,task)){
        if(task<0)throw std::invalid_argument("IRQ context has no actual source task identity");
        storage_->irqIssued=true;
        std::lock_guard<std::mutex> lock(context_lifecycle_detail::storageMutex);
        if(!context_lifecycle_detail::storages.emplace(storage_->context.get(),storage_).second)throw std::logic_error("IRQ context allocation already registered");
    }
public:
    GuestContextStorage(PS2Runtime& runtime, int32_t task)
        : storage_(std::make_shared<context_lifecycle_detail::Storage>(runtime, task)) {
        if(task < 1) throw std::invalid_argument("Actual guest context has no task identity");
        std::lock_guard<std::mutex> lock(context_lifecycle_detail::storageMutex);
        auto& registry = context_lifecycle_detail::storages;
        auto old = registry.find(storage_->context.get());
        if(old != registry.end()) throw std::logic_error("Actual guest context allocation is already registered");
        registry.emplace(storage_->context.get(), storage_);
    }
    GuestContextStorage(const GuestContextStorage&) = delete;
    GuestContextStorage& operator=(const GuestContextStorage&) = delete;
    R5900Context* get() const noexcept { return storage_->context.get(); }
    ~GuestContextStorage() noexcept {
        context_lifecycle_detail::observeEnding(storage_);
        try {
            std::lock_guard<std::mutex> lock(context_lifecycle_detail::storageMutex);
            auto& registry = context_lifecycle_detail::storages;
            auto found = registry.find(get());
            if(found != registry.end() && found->second.lock() == storage_) registry.erase(found);
        } catch(...) {
            try { storage_->runtime->requestStop(); } catch(...) {}
        }
    }
};

inline std::shared_ptr<const void> retainActualGuestContextStorage(PS2Runtime& runtime, R5900Context& context) {
    if(currentRuntime() != &runtime || currentContext() != &context ||
       !ps2ActualGuestExecutionDepth(&runtime) || runtime.isStopRequested())
        throw std::runtime_error("Context lifetime capture lacks actual guest execution");
    std::lock_guard<std::mutex> lock(context_lifecycle_detail::storageMutex);
    auto found = context_lifecycle_detail::storages.find(&context);
    auto storage = found == context_lifecycle_detail::storages.end() ? nullptr : found->second.lock();
    if(storage && storage->embedded && storage->task == -1 && storage->runtime == &runtime &&
       &context == &runtime.cpu() && !storage->ended.load(std::memory_order_acquire)) {
        if(ps2_sched::currentThread() < 1) throw std::runtime_error("Primary context has no genuine guest task");
        storage->task = ps2_sched::currentThread(); storage->hostThread = std::this_thread::get_id();
    }
    if(!storage || storage->runtime != &runtime || storage->task != ps2_sched::currentThread() ||
       storage->hostThread != std::this_thread::get_id() || storage->ended.load(std::memory_order_acquire))
        throw std::runtime_error("Context lifetime capture is foreign or already ended");
    return std::static_pointer_cast<const void>(storage);
}
inline bool matchesActualGuestContextStorage(PS2Runtime& runtime, R5900Context& context,
                                             const std::shared_ptr<const void>& lifetime) {
    if(!lifetime) return false;
    std::lock_guard<std::mutex> lock(context_lifecycle_detail::storageMutex);
    auto found = context_lifecycle_detail::storages.find(&context);
    auto storage = found == context_lifecycle_detail::storages.end() ? nullptr : found->second.lock();
    return storage && storage->runtime == &runtime && (storage->task>=1||(storage->task==0&&storage->irqIssued)) &&
        !storage->ended.load(std::memory_order_acquire) && lifetime.get() == storage.get() &&
        !lifetime.owner_before(storage) && !storage.owner_before(lifetime);
}
static_assert(sizeof(R5900Context) == 1648);
// ColdSource retention is available. Transfer of an ended graphics task to a
// different task remains a separate same-bank ownership transaction.
inline constexpr bool CrossTaskGraphicsContextHandoffImplemented = false;
} // namespace reo_parent_natural
