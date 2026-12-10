#include "parent_natural_runtime.h"
#include "bounded_graphics_entry_filter.h"
#include "parent_source_failure.h"
#include "parent_first_entry.h"
#include "pre_entry_control_journal.h"
#include "resident_vif_live_hooks.h"
#include <map>
#include <atomic>
#include <stdexcept>
#include <cstdio>
extern uint32_t ps2IoRegLockDepth()noexcept;
namespace reo_parent_natural {
std::atomic<size_t> actualOwnerBindingCount{0};
namespace {
struct Binding {std::weak_ptr<ControlTarget> target;R5900Context* actualContext=nullptr;bool tombstone=false;};
std::mutex bindingsMutex;
std::map<const void*,Binding> bindings;
// bindings.size(), written only under bindingsMutex. Lets the per-guest-access
// lookups below skip the global lock when nothing is bound (every route with the
// GPU parent/source owners off); a non-empty map, tombstones included, still takes
// the locked path, so guarded behaviour is unchanged. Profiled 2026-10-18: the
// unconditional lock+scan cost ~40% of the guest render thread's samples.
std::atomic<size_t>& bindingCount=actualOwnerBindingCount;
std::atomic<uint64_t> coldSessions{1};
std::atomic<uint64_t> bindingGeneration{1};
thread_local std::shared_ptr<ControlTarget> cachedTarget;
thread_local const void* cachedRam=nullptr;
thread_local uint64_t cachedGeneration=0,cachedEpoch=0;
void preflightBindingGeneration(){if(bindingGeneration.load(std::memory_order_relaxed)==UINT64_MAX)throw std::overflow_error("Source binding generation exhausted");}
void changedBindingGeneration()noexcept{bindingGeneration.fetch_add(1,std::memory_order_release);}
thread_local PS2Runtime* actualRuntime=nullptr;
thread_local R5900Context* actualContext=nullptr;
std::shared_ptr<ControlTarget> checked(const void* ram) {
    auto t=findActualOwnerTarget(ram);if(!t)return {};
    t->requireHealthy();
    if((t->ownsAnySource()||t->readyForSelection())&&(!actualRuntime||actualRuntime!=t->runtimeIdentity()||!actualContext))
        throw std::runtime_error("Owned parent access lacks its actual guest execution scope");
    return t;
}
std::shared_ptr<ControlTarget> forContext(R5900Context* ctx) {
    if(bindingCount.load(std::memory_order_acquire)==0)return {};
    std::lock_guard<std::mutex> lock(bindingsMutex);
    for(const auto& pair:bindings)if(pair.second.actualContext==ctx){
        if(pair.second.tombstone)throw std::runtime_error("Stopped parent context remains opaque");
        auto t=pair.second.target.lock();
        if(!t)throw std::runtime_error("Actual parent context owner expired before handoff");
        return t;}
    return {};
}
}
void installActualOwnerTarget(const std::shared_ptr<ControlTarget>& t) {
    if(!t||!t->ramIdentity()||!t->sprIdentity()||!t->contextIdentity()||!t->runtimeIdentity()||!t->epoch())
        throw std::invalid_argument("Actual cold owner binding is incomplete");
    std::lock_guard<std::mutex> lock(bindingsMutex);
    if(bindings.count(t->ramIdentity()))throw std::runtime_error("Cold rebind requires an actual context/owner-stop certificate");
    preflightBindingGeneration();bindings.emplace(t->ramIdentity(),Binding{t,t->contextIdentity(),false});
    bindingCount.store(bindings.size(),std::memory_order_release);changedBindingGeneration();
}
uint64_t issueActualColdSession(){
    auto next=coldSessions.load(std::memory_order_relaxed);
    for(;;){if(next==UINT64_MAX)throw std::overflow_error("Actual cold parent sessions exhausted");
        if(coldSessions.compare_exchange_weak(next,next+1,std::memory_order_relaxed))return next;}
}
void stopActualOwnerTarget(const std::shared_ptr<ControlTarget>& t) {
    if(!t)return;std::lock_guard<std::mutex> lock(bindingsMutex);
    auto found=bindings.find(t->ramIdentity());
    if(found==bindings.end()||found->second.target.lock()!=t)throw std::invalid_argument("Foreign parent binding stop");
    preflightBindingGeneration();
    if(t->ownsAnySource())found->second.tombstone=true;
    else bindings.erase(found); // No GPU source was selected; cold CPU still authoritative.
    bindingCount.store(bindings.size(),std::memory_order_release);
    changedBindingGeneration();
}
uint64_t actualOwnerBindingGeneration()noexcept{return bindingGeneration.load(std::memory_order_acquire);}
// Called by code the generator emitted without source guards (PS2RECOMP_UNGUARDED_RANGES) when
// it is entered while an owner is bound; those bodies declare it themselves.
[[noreturn]] void refuseUnguardedSource(uint32_t pc){
    if(actualRuntime)actualRuntime->requestStop();
    char message[96];std::snprintf(message,sizeof message,"Unguarded generated code at 0x%06X ran with a bound source owner",pc);
    throw OwnedSourceFailure(message);
}
std::shared_ptr<ControlTarget> findActualOwnerTarget(const void* ram) {
    if(bindingCount.load(std::memory_order_acquire)==0)return {};
    const uint64_t generation=actualOwnerBindingGeneration();
    const bool scoped=actualRuntime&&actualRuntime->memory().getRDRAM()==ram;
    if(scoped&&cachedRam==ram&&cachedGeneration==generation&&(!cachedTarget||cachedEpoch==cachedTarget->epoch()))return cachedTarget;
    if(scoped){cachedTarget.reset();cachedRam=ram;cachedGeneration=0;cachedEpoch=0;}
    std::shared_ptr<ControlTarget> result;
    try{std::lock_guard<std::mutex> lock(bindingsMutex);auto found=bindings.find(ram);
        if(found!=bindings.end()){
            if(found->second.tombstone)throw std::runtime_error("Stopped GPU parent source remains guarded");
            result=found->second.target.lock();if(!result)throw std::runtime_error("Actual parent callback expired before source retirement");
        }
        // The map and this stamp are observed under the same registry lock.
        if(scoped){cachedTarget=result;cachedGeneration=actualOwnerBindingGeneration();cachedEpoch=result?result->epoch():0;}
    }catch(...){throwOwnedSourceFailure(actualRuntime);}
    return result;
}
AccessScope::AccessScope(PS2Runtime* r,R5900Context* c):priorRuntime_(actualRuntime),priorContext_(actualContext),priorCachedTarget_(cachedTarget),priorCachedRam_(cachedRam),priorCachedGeneration_(cachedGeneration),priorCachedEpoch_(cachedEpoch){
    actualRuntime=r;actualContext=c;if(!r||cachedRam!=r->memory().getRDRAM()){cachedTarget.reset();cachedRam=nullptr;cachedGeneration=0;cachedEpoch=0;}
}
AccessScope::~AccessScope(){actualRuntime=priorRuntime_;actualContext=priorContext_;cachedTarget=std::move(priorCachedTarget_);cachedRam=priorCachedRam_;cachedGeneration=priorCachedGeneration_;cachedEpoch=priorCachedEpoch_;}
PS2Runtime* currentRuntime()noexcept{return actualRuntime;}
R5900Context* currentContext()noexcept{return actualContext;}
Origins parserBegin(const void* ram,const uint8_t* p,uint32_t n){auto t=checked(ram);return t&&(t->ownsAnySource()||t->readyForSelection())?t->beginParser(p,n):Origins{};}
Origins parserSlice(const void* ram,const Origins& x,uint32_t at,uint32_t n){if(!x)return {};auto t=checked(ram);if(!t)throw std::runtime_error("Owned parser tape lost its owner");return t->sliceOrigins(x,at,n);}
Origins parserConcat(const void* ram,const Origins& a,const Origins& b){auto t=checked(ram);if(!t){if(a||b)throw std::runtime_error("Owned parser concatenate lost owner");return {};}if(!a&&!b)return {};if(!a||!b)throw std::runtime_error("Owned parser remainder lost a typed DMA origin");return t->concatOrigins(a,b);}
void parserRequireRaw(const void* ram,const Origins& x,uint32_t at,uint32_t n){if(!x)return;auto t=checked(ram);if(!t)throw std::runtime_error("Owned parser raw read lost owner");t->requireRaw(x,at,n);}
bool parserHasOpaque(const void* ram,const Origins& x,uint32_t at,uint32_t n){if(!x)return false;auto t=checked(ram);if(!t)throw std::runtime_error("Owned parser query lost owner");return t->hasOpaque(x,at,n);}
bool parserOpaqueUnpack(PS2Memory& memory,const Origins& x,uint32_t at,uint32_t n,uint32_t command,uint32_t tops,uint32_t cycle,uint32_t mode){if(!x||!parserHasOpaque(memory.getRDRAM(),x,at,n))return false;auto t=checked(memory.getRDRAM());auto operation=t->opaqueUnpack(x,at,n,command,tops,cycle,mode);reo_resident_live::opaqueParentUnpack(memory,std::move(operation));return true;}
bool appendActualParserBytes(const void* ram,std::vector<uint8_t>& bytes,Origins& x,uint32_t address,uint32_t n,bool spr){auto t=checked(ram);if(!t||(!t->ownsAnySource()&&!t->readyForSelection()))return false;if(!x)x=t->emptyOrigins();t->appendParser(bytes,x,address,n,spr);return true;}
void bindActualParserBytes(const void* ram,const uint8_t* p,uint32_t n,const Origins& x){if(!x)return;auto t=checked(ram);if(!t)throw std::runtime_error("Owned DMA copy lost owner before binding");t->bindParser(p,n,x);}
} // namespace reo_parent_natural
namespace {
using namespace reo_parent_natural;
void sourceRead(const void* ram,SourceSpace space,uint32_t at,uint32_t n){try{auto t=findActualOwnerTarget(ram);if(!t)return;t->requireHealthy();if(!t->ownsAnySource()&&!t->readyForSelection())return;auto* c=currentContext();if(!c||currentRuntime()!=t->runtimeIdentity())throw std::runtime_error("Owned raw read has no bound guest scope");t->read(space,at,n,c,c->pc);}catch(...){reo_parent_natural::throwOwnedSourceFailure(reo_parent_natural::currentRuntime());}}
void sourceWrite(const void* ram,SourceSpace space,uint32_t at,uint32_t n){try{auto t=findActualOwnerTarget(ram);if(!t)return;t->requireHealthy();if(!t->ownsAnySource()&&!t->readyForSelection())return;auto* c=currentContext();if(!c||currentRuntime()!=t->runtimeIdentity())throw std::runtime_error("Owned raw write has no bound guest scope");t->beforeUnknownWrite(space,at,n,c,c->pc);}catch(...){reo_parent_natural::throwOwnedSourceFailure(reo_parent_natural::currentRuntime());}}
std::shared_ptr<ControlTarget> contextTarget(R5900Context* ctx){
    auto t=forContext(ctx);if(!t)return {};t->requireHealthy();
    if(!t->ownsAnySource()&&!t->readyForSelection())return {};
    if(currentRuntime()!=t->runtimeIdentity()||currentContext()!=ctx)
        throw std::runtime_error("Actual parent context access lacks its bound guest scope");
    return t;
}
}
void ReoNaturalBeforeActualAllocator(uint8_t* ram,R5900Context& ctx,PS2Runtime& r){reo_parent_natural::AccessScope scope(&r,&ctx);auto t=reo_parent_natural::findActualOwnerTarget(ram);if(t){t->requireHealthy();if(t->readyForSelection())t->beforeAllocator(ram,ctx,r);}}
bool ReoNaturalAtActualAllocatorReturn(uint8_t* ram,R5900Context& ctx,PS2Runtime& r){reo_parent_natural::AccessScope scope(&r,&ctx);auto t=reo_parent_natural::findActualOwnerTarget(ram);if(t)t->requireHealthy();return t&&t->readyForSelection()?t->atAllocatorReturn(ram,ctx,r):false;}
void ps2ParentBeforeFastRead(const void* ram,uint32_t at,uint32_t n){sourceRead(ram,reo_parent_natural::SourceSpace::Ram,at,n);}
void ps2ParentBeforeFastWrite(const void* ram,uint32_t at,uint32_t n){reo_parent_natural::invalidateActualPreEntryControlBytes(ram,at,n);sourceWrite(ram,reo_parent_natural::SourceSpace::Ram,at,n);}
void ps2ParentBeforeScratchpadRead(const void* ram,uint32_t at,uint32_t n){sourceRead(ram,reo_parent_natural::SourceSpace::Spr,at,n);}
void ps2ParentBeforeScratchpadWrite(const void* ram,uint32_t at,uint32_t n){sourceWrite(ram,reo_parent_natural::SourceSpace::Spr,at,n);}
void ps2ParentBeforeContextRead(R5900Context* ctx,uint32_t at,uint32_t n){try{auto t=contextTarget(ctx);if(t)t->read(reo_parent_natural::SourceSpace::Context,at,n,ctx,ctx->pc);}catch(...){reo_parent_natural::throwOwnedSourceFailure(reo_parent_natural::currentRuntime());}}
void ps2ParentBeforeUnknownContextWrite(R5900Context* ctx,uint32_t at,uint32_t n){try{auto t=contextTarget(ctx);if(t)t->beforeUnknownWrite(reo_parent_natural::SourceSpace::Context,at,n,ctx,ctx->pc);}catch(...){reo_parent_natural::throwOwnedSourceFailure(reo_parent_natural::currentRuntime());}}
void ps2ParentPrepareFastWrite(const void* ram,uint32_t at,const void* data,uint32_t n){auto t=reo_parent_natural::checked(ram);if(t&&(t->ownsAnySource()||t->readyForSelection())){auto* c=reo_parent_natural::currentContext();if(!c)throw std::runtime_error("Raw store lacks actual context");t->prepareRawWrite(reo_parent_natural::SourceSpace::Ram,at,data,n,c,c->pc);}}
void ps2ParentCompleteFastWrite(const void* ram,uint32_t at,uint32_t n){auto t=reo_parent_natural::checked(ram);if(t&&(t->ownsAnySource()||t->readyForSelection())){auto* c=reo_parent_natural::currentContext();if(!c)throw std::runtime_error("Raw store completion lacks actual context");t->completedRawWrite(reo_parent_natural::SourceSpace::Ram,at,n,c,c->pc);}}
void ps2ParentPrepareContextWrite(R5900Context* c,uint32_t at,const void* data,uint32_t n){auto t=contextTarget(c);if(t)t->prepareRawWrite(reo_parent_natural::SourceSpace::Context,at,data,n,c,c->pc);}
void ps2ParentCompleteContextWrite(R5900Context* c,uint32_t at,uint32_t n){auto t=contextTarget(c);if(t)t->completedRawWrite(reo_parent_natural::SourceSpace::Context,at,n,c,c->pc);}

namespace reo_parent_natural {
std::atomic<bool> actualFirstEntryEnrollmentFlag{false};
void setActualFirstEntryEnrollmentRequested(bool value)noexcept{actualFirstEntryEnrollmentFlag.store(value,std::memory_order_release);}
bool actualFirstEntryEnrollmentRequested()noexcept{return actualFirstEntryEnrollmentFlag.load(std::memory_order_acquire);}
void ensureActualFirstGraphicsEntry(uint8_t* ram,R5900Context& ctx,PS2Runtime& runtime,uint32_t entry,
                                   const FirstEntryInvocationHandle& invocation){
    if(!actualFirstEntryEnrollmentRequested())return;
    if(ps2IoRegLockDepth()!=0u)throw std::logic_error("First graphics enrollment must leave actual IO ownership");
    reo_resident_live::FirstEntryVuFrontier frontier{};
    try{
        if(!isActualFirstGraphicsEntry(entry)||ram!=runtime.memory().getRDRAM()||ctx.pc!=entry||!invocation||
           currentRuntime()!=&runtime||currentContext()!=&ctx||!ps2ActualGuestExecutionDepth(&runtime)||runtime.isStopRequested())
            throw std::runtime_error("First graphics enrollment lacks the actual original entry/EE scope");
        if(auto existing=findActualOwnerTarget(ram)){existing->requireHealthy();if(existing->runtimeIdentity()!=&runtime||existing->contextIdentity()!=&ctx)throw std::runtime_error("First graphics entry reached a foreign existing source owner");return;}
        if(!boundedGraphicsFirstEntryMatches(runtime,ctx,entry))return;
        frontier=reo_resident_live::prepareFirstEntryVuFrontierOnEe(runtime);
        auto capture=std::shared_ptr<const ColdEntry>(new ColdEntry(invocation,frontier.epoch,frontier.generation,frontier.cold));
        // The submitting EE retains every recursive GuestExecutionScope level
        // through snapshot, actual initial upload fence and owner registration.
        // No Session/arbiter/IO lock survives this real FIFO completion wait.
        auto request=requestActualFirstEntryEnrollment(capture);request->wait();capture->requireOnEe();
        auto owner=findActualOwnerTarget(ram);if(!owner||owner->runtimeIdentity()!=&runtime||owner->contextIdentity()!=&ctx||owner->epoch()!=frontier.epoch)
            throw std::runtime_error("First graphics enrollment did not bind its actual factory owner");
        owner->requireHealthy();reo_resident_live::completeFirstEntryVuFrontierOnEe(runtime,frontier);
    }catch(...){reo_resident_live::failFirstEntryVuFrontierOnEe(runtime);throwOwnedSourceFailure(&runtime);}
}
} // namespace reo_parent_natural

#include "pre_entry_control_journal.inl"
