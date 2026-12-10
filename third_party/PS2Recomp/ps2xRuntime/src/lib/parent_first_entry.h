#pragma once
#include "parent_context_lifecycle.h"
#include "pre_entry_control_journal.h"
#include <atomic>
#include <thread>
namespace reo_source_instrumentation {class EntryScope;}
namespace reo_parent_natural {
class ColdEntry;
class FirstEntryInvocation final {
    friend class reo_source_instrumentation::EntryScope;
    friend class ColdEntry;
    PS2Runtime* runtime_; R5900Context* context_;
    int32_t task_; std::thread::id thread_;
    uint32_t originalEntry_;PS2Runtime::RecompiledFunction originalBody_;
    std::shared_ptr<const void> storage_;
    std::atomic<bool> active_{true};
    std::function<void()> requireEeScope_;
    FirstEntryInvocation(PS2Runtime& rt,R5900Context& ctx,std::function<void()> requireScope)
      :runtime_(&rt),context_(&ctx),task_(ps2_sched::currentThread()),thread_(std::this_thread::get_id()),
       originalEntry_(ctx.pc),originalBody_(rt.lookupFunction(ctx.pc)),
       storage_(retainActualGuestContextStorage(rt,ctx)),requireEeScope_(std::move(requireScope)){}
public:
    FirstEntryInvocation(const FirstEntryInvocation&)=delete;
};
using FirstEntryInvocationHandle=std::shared_ptr<const FirstEntryInvocation>;
class ColdEntry final {
    friend void ensureActualFirstGraphicsEntry(uint8_t*,R5900Context&,PS2Runtime&,uint32_t,const FirstEntryInvocationHandle&);
    FirstEntryInvocationHandle invocation_;
    const void* ram_;const void* spr_;uint64_t epoch_,generation_;
    std::vector<uint8_t> ramBytes_,sprBytes_;
    R5900Context contextBytes_;
    std::shared_ptr<const reo_resident_live::ColdBank> vuCold_;
    PreEntryControlSnapshotHandle preEntryControls_;
    ColdEntry(FirstEntryInvocationHandle invocation,uint64_t epoch,uint64_t generation,
              std::shared_ptr<const reo_resident_live::ColdBank> vuCold)
      :invocation_(std::move(invocation)),ram_(invocation_->runtime_->memory().getRDRAM()),
       spr_(invocation_->runtime_->memory().getScratchpad()),epoch_(epoch),generation_(generation),
       ramBytes_(0x2000000u),sprBytes_(0x4000u),vuCold_(std::move(vuCold)) {
        requireOnEe();if(!ram_||!spr_||!epoch_||!generation_)throw std::invalid_argument("Incomplete authentic first graphics source");
        preEntryControls_=captureActualPreEntryControlsAtCold(runtime(),context(),contextLifetime());
        std::memcpy(ramBytes_.data(),ram_,ramBytes_.size());std::memcpy(sprBytes_.data(),spr_,sprBytes_.size());
        std::memcpy(&contextBytes_,invocation_->context_,sizeof(contextBytes_));
    }
public:
    ColdEntry(const ColdEntry&)=delete;
    PS2Runtime& runtime()const noexcept{return *invocation_->runtime_;}
    R5900Context& context()const noexcept{return *invocation_->context_;}
    const void* ramIdentity()const noexcept{return ram_;}
    const void* sprIdentity()const noexcept{return spr_;}
    const std::shared_ptr<const void>& contextLifetime()const noexcept{return invocation_->storage_;}
    uint64_t epoch()const noexcept{return epoch_;}uint64_t generation()const noexcept{return generation_;}
    int32_t task()const noexcept{return invocation_->task_;}
    uint32_t originalEntry()const noexcept{return invocation_->originalEntry_;}
    PS2Runtime::RecompiledFunction originalBodyIdentity()const noexcept{return invocation_->originalBody_;}
    const PreEntryControlSnapshotHandle& preEntryControls()const noexcept{return preEntryControls_;}
    const void* initialRam()const noexcept{return ramBytes_.data();}
    const void* initialSpr()const noexcept{return sprBytes_.data();}
    const void* initialContext()const noexcept{return &contextBytes_;}
    const std::shared_ptr<const reo_resident_live::ColdBank>& vuCold()const noexcept{return vuCold_;}
    size_t queueBytes()const noexcept{return 16u+ramBytes_.size()+sprBytes_.size()+sizeof(contextBytes_)+(vuCold_?sizeof(*vuCold_):0u);}
    void requireOnOwner()const {
        if(!invocation_||!invocation_->active_.load(std::memory_order_acquire)||runtime().isStopRequested()||
           runtime().memory().getRDRAM()!=ram_||runtime().memory().getScratchpad()!=spr_||
           !matchesActualGuestContextStorage(runtime(),context(),contextLifetime()))
            throw std::runtime_error("First graphics capture lost genuine current Context/storage lifetime");
    }
    void requireOnEe()const {
        requireOnOwner();if(!originalBodyIdentity()||runtime().lookupFunction(originalEntry())!=originalBodyIdentity()||
           currentRuntime()!=&runtime()||currentContext()!=&context()||
           !ps2ActualGuestExecutionDepth(&runtime())||ps2_sched::currentThread()!=task()||
           std::this_thread::get_id()!=invocation_->thread_)
            throw std::runtime_error("First graphics capture lost its actual EntryScope/task/EE ownership");
        if(!invocation_->requireEeScope_)throw std::runtime_error("First graphics capture has no genuine current source scope");
        invocation_->requireEeScope_();
    }
};
using ColdEntryHandle=std::shared_ptr<const ColdEntry>;
// Registration is published by initialization of the actual same-Device owner.
// No separate environment switch or complete/live readiness gate is introduced.
inline bool isActualFirstGraphicsEntry(uint32_t entry)noexcept{
    switch(entry){case 0x199d00u:case 0x19bbd0u:case 0x191280u:case 0x196010u:case 0x18f6a0u:
        case 0x18f710u:case 0x1921b0u:case 0x18f570u:case 0x18fdf0u:
        case 0x18f970u:case 0x18fce0u:case 0x18f880u:case 0x18f7e0u:case 0x197490u:case 0x197900u:return true;
        default:return false;}
}
void setActualFirstEntryEnrollmentRequested(bool)noexcept;
bool actualFirstEntryEnrollmentRequested()noexcept;
std::shared_ptr<OwnerRequest> requestActualFirstEntryEnrollment(ColdEntryHandle);
void ensureActualFirstGraphicsEntry(uint8_t*,R5900Context&,PS2Runtime&,uint32_t,const FirstEntryInvocationHandle&);
} // namespace reo_parent_natural
namespace reo_resident_live {
struct FirstEntryVuFrontier {uint64_t epoch=0,generation=0;std::shared_ptr<const ColdBank> cold;};
// This specific first enrollment waits while EE remains owned. Existing GPU
// banks are retired/reused; only an untouched CPU-authoritative bank is copied.
FirstEntryVuFrontier prepareFirstEntryVuFrontierOnEe(PS2Runtime&);
void completeFirstEntryVuFrontierOnEe(PS2Runtime&,const FirstEntryVuFrontier&);
void failFirstEntryVuFrontierOnEe(PS2Runtime&)noexcept;
}
