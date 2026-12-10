#pragma once
#include "parent_context_lifecycle.h"
#include "parent_source_failure.h"
#include "tools/parallel_gs_backend/resident_geometry/explicit_source_write.hpp"
#include "ps2_syscalls.h"
#include "ps2_stubs.h"
#include <array>
#include <limits>
namespace ps2_syscalls {bool dispatchNumericSyscall(uint32_t,uint8_t*,R5900Context*,PS2Runtime*);}
namespace reo_source_instrumentation {class EntryScope;}
namespace reo_parent_natural {
enum class NativeRoutine:uint32_t {Abs=1,Rand,Srand,GetThreadId,EndOfHeap,GetMemorySize};
enum class NativeReturnRole:uint32_t {Integer=1,KernelControl=2,GuestPointer=3};
struct NativeReadWitness {SourceSpace space;uint32_t offset,bytes;};
class NativeInvocationScope;
class NativeDispatchScope;
inline thread_local NativeInvocationScope* actualNativeInvocation=nullptr;
inline thread_local NativeDispatchScope* actualNativeDispatch=nullptr;
struct NativeInvocationLife final {bool active=true;};
inline PS2Runtime::RecompiledFunction nativeRoutineFunction(NativeRoutine routine){
    switch(routine){
    case NativeRoutine::Abs:return &ps2_stubs::abs;
    case NativeRoutine::Rand:return &ps2_stubs::rand;
    case NativeRoutine::Srand:return &ps2_stubs::srand;
    case NativeRoutine::GetThreadId:return &ps2_syscalls::GetThreadId;
    case NativeRoutine::EndOfHeap:return &ps2_syscalls::EndOfHeap;
    case NativeRoutine::GetMemorySize:return &ps2_syscalls::GetMemorySize;
    }throw std::invalid_argument("Unreviewed native routine has no scalar return contract");
}
class NativeDispatchScope final {
    friend bool ps2_syscalls::dispatchNumericSyscall(uint32_t,uint8_t*,R5900Context*,PS2Runtime*);
    PS2Runtime* runtime_;R5900Context* context_;PS2Runtime::RecompiledFunction function_;
    NativeDispatchScope* prior_;uint32_t number_,pc_;int32_t task_;std::thread::id thread_;bool active_=false;
    NativeDispatchScope(PS2Runtime& runtime,R5900Context& context,uint32_t number,PS2Runtime::RecompiledFunction function,const std::shared_ptr<ControlTarget>& target)
      :runtime_(&runtime),context_(&context),function_(function),prior_(actualNativeDispatch),number_(number),pc_(context.pc),
       task_(ps2_sched::currentThread()),thread_(std::this_thread::get_id()){
        if(!target||(!target->ownsAnySource()&&!target->readyForSelection()))return;
        try{
        if(currentRuntime()!=runtime_||currentContext()!=context_||!ps2ActualGuestExecutionDepth(runtime_)||runtime_->isStopRequested()||target->runtimeIdentity()!=runtime_)
            throw std::invalid_argument("Native syscall dispatch lacks actual guest execution");
        // Only these genuine switch arms construct this private record.
        if(!((function==&ps2_syscalls::GetThreadId&&(number==0x2fu||number==uint32_t(-0x2f)))||
             (function==&ps2_syscalls::EndOfHeap&&number==0x3eu)))
            throw std::invalid_argument("Native dispatch record is outside reviewed actual switch arms");
        actualNativeDispatch=this;active_=true;
        }catch(...){throwOwnedSourceFailure(runtime_);}
    }
public:
    NativeDispatchScope(const NativeDispatchScope&)=delete;
    ~NativeDispatchScope(){if(active_)actualNativeDispatch=prior_;}
    bool matches(PS2Runtime& runtime,R5900Context& context,PS2Runtime::RecompiledFunction function,uint32_t pc)const noexcept{
        return actualNativeDispatch==this&&runtime_==&runtime&&context_==&context&&function_==function&&pc_==pc&&
            task_==ps2_sched::currentThread()&&thread_==std::this_thread::get_id();
    }
    uint32_t number()const noexcept{return number_;}
};
class NativeControlReturn final {
    friend class NativeInvocationScope;
    std::shared_ptr<ControlTarget> target_;std::shared_ptr<const NativeInvocationLife> life_;
    PS2Runtime* runtime_;R5900Context* context_;NativeRoutine routine_;NativeReturnRole role_;
    uint64_t epoch_,binding_;uint32_t entryPc_,dispatchNumber_,bytes_;
    int32_t task_;std::thread::id thread_;PS2Runtime::RecompiledFunction function_;
    std::array<NativeReadWitness,8> reads_{};uint32_t readCount_;
    std::array<uint8_t,32> value_{};
    mutable bool claimed_=false;
    NativeControlReturn(const NativeInvocationScope&,const void*,uint32_t);
public:
    NativeControlReturn(const NativeControlReturn&)=delete;
    PS2Runtime& runtime()const noexcept{return *runtime_;}
    R5900Context& context()const noexcept{return *context_;}
    const ControlTarget* issuerTarget()const noexcept{return target_.get();}
    NativeRoutine routine()const noexcept{return routine_;}
    NativeReturnRole role()const noexcept{return role_;}
    uint64_t epoch()const noexcept{return epoch_;}
    uint64_t bindingGeneration()const noexcept{return binding_;}
    uint32_t entryPc()const noexcept{return entryPc_;}
    uint32_t dispatchNumber()const noexcept{return dispatchNumber_;}
    uint32_t bytes()const noexcept{return bytes_;}
    const void* data()const noexcept{return value_.data();}
    uint32_t readCount()const noexcept{return readCount_;}
    const NativeReadWitness& read(uint32_t index)const{if(index>=readCount_)throw std::out_of_range("Native read witness");return reads_[index];}
    void validateBeforeActualNativeStore(const ControlTarget&,R5900Context&,uint32_t,const void*,uint32_t)const;
    void claimBeforeActualNativeStore(const ControlTarget& target,R5900Context& context,uint32_t offset,const void* data,uint32_t bytes)const{
        validateBeforeActualNativeStore(target,context,offset,data,bytes);
        if(claimed_)throw std::invalid_argument("Native scalar return event already consumed");claimed_=true;
    }
};
using NativeControlReturnHandle=std::shared_ptr<const NativeControlReturn>;
class NativeControlWriteTarget {
public:virtual ~NativeControlWriteTarget()=default;
    virtual SourceWritePermit beginAuthenticatedNativeControlWrite(R5900Context&,const NativeControlReturnHandle&,uint32_t,const void*,uint32_t)=0;
};
class NativeInvocationScope final {
    friend class NativeControlReturn;
    friend void ps2_stubs::abs(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ps2_stubs::rand(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ps2_stubs::srand(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ps2_syscalls::GetThreadId(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ps2_syscalls::EndOfHeap(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ps2_syscalls::GetMemorySize(uint8_t*,R5900Context*,PS2Runtime*);
    std::shared_ptr<ControlTarget> target_;std::shared_ptr<NativeInvocationLife> life_;
    PS2Runtime* runtime_;R5900Context* context_;NativeRoutine routine_;NativeReturnRole role_;
    NativeInvocationScope* prior_;NativeDispatchScope* dispatch_=nullptr;
    PS2Runtime::RecompiledFunction function_;uint64_t epoch_=0,binding_=0;
    uint32_t entryPc_=0,dispatchNumber_=0;int32_t task_=0;std::thread::id thread_;
    std::array<NativeReadWitness,8> reads_{};uint32_t readCount_=0;bool returned_=false;
    NativeInvocationScope(PS2Runtime* runtime,R5900Context* context,NativeRoutine routine,const std::shared_ptr<ControlTarget>& target)
      :target_(target),runtime_(runtime),context_(context),routine_(routine),
       role_(routine==NativeRoutine::EndOfHeap?NativeReturnRole::GuestPointer:
             routine==NativeRoutine::GetThreadId||routine==NativeRoutine::GetMemorySize?NativeReturnRole::KernelControl:NativeReturnRole::Integer),
       prior_(actualNativeInvocation),function_(nativeRoutineFunction(routine)),thread_(std::this_thread::get_id()){
        if(!target_||(!target_->ownsAnySource()&&!target_->readyForSelection())){target_.reset();return;}
        try{
        if(!runtime_||!context_||target_->runtimeIdentity()!=runtime_||currentRuntime()!=runtime_||currentContext()!=context_||
           !ps2ActualGuestExecutionDepth(runtime_)||runtime_->isStopRequested())throw std::invalid_argument("Native body lacks actual selected guest invocation");
        target_->requireHealthy();target_->read(SourceSpace::Context,offsetof(R5900Context,pc),4,context_,context_->pc);
        entryPc_=context_->pc;epoch_=target_->epoch();binding_=actualOwnerBindingGeneration();task_=ps2_sched::currentThread();
        if(task_<1)throw std::invalid_argument("Native body lacks actual guest task");
        if(actualNativeDispatch&&actualNativeDispatch->matches(*runtime_,*context_,function_,entryPc_)){
            dispatch_=actualNativeDispatch;dispatchNumber_=dispatch_->number();
        }else if(runtime_->lookupFunction(entryPc_)!=function_)throw std::invalid_argument("Native body differs from actual registered entry function");
        life_=std::make_shared<NativeInvocationLife>();actualNativeInvocation=this;
        }catch(...){throwOwnedSourceFailure(runtime_);}
    }
    void validate()const{
        if(!target_||!life_||!life_->active||actualNativeInvocation!=this||currentRuntime()!=runtime_||currentContext()!=context_||
           !ps2ActualGuestExecutionDepth(runtime_)||runtime_->isStopRequested()||context_->pc!=entryPc_||
           target_->epoch()!=epoch_||actualOwnerBindingGeneration()!=binding_||ps2_sched::currentThread()!=task_||thread_!=std::this_thread::get_id())
            throw std::invalid_argument("Stale/foreign native source invocation");
        target_->requireHealthy();
        if(dispatch_){if(actualNativeDispatch!=dispatch_||!dispatch_->matches(*runtime_,*context_,function_,entryPc_))throw std::invalid_argument("Native numeric dispatch ended before return");}
        else if(runtime_->lookupFunction(entryPc_)!=function_)throw std::invalid_argument("Actual native function binding changed before return");
    }
public:
    NativeInvocationScope(const NativeInvocationScope&)=delete;
    ~NativeInvocationScope(){if(life_)life_->active=false;if(target_)actualNativeInvocation=prior_;}
    void guardedRead(ControlTarget& target,R5900Context& context,SourceSpace space,uint32_t offset,uint32_t bytes){
        validate();if(&target!=target_.get()||&context!=context_||returned_)throw std::invalid_argument("Native read differs from actual invocation");
        // These six pinned bodies have no guest-memory input. Only abs/srand
        // read a0.low32; EndOfHeap's null-runtime fallback is not selected.
        if(space!=SourceSpace::Context||offset!=64u||bytes!=4u||
           (routine_!=NativeRoutine::Abs&&routine_!=NativeRoutine::Srand))
            throw std::invalid_argument("Native body read exceeds its complete reviewed input set");
        if(readCount_==reads_.size())throw std::length_error("Native input witness exhausted");
        reads_[readCount_++]={space,offset,bytes};
    }
    NativeControlReturnHandle captureReturn(R5900Context& context,const void* bytes,uint32_t count){
        validate();if(&context!=context_||returned_||count!=16u||!bytes)throw std::invalid_argument("Native return differs from reviewed U32 architectural result");
        if((routine_==NativeRoutine::Abs||routine_==NativeRoutine::Srand)&&readCount_!=1u)throw std::invalid_argument("Native result lacks its guarded actual a0 read");
        // Allocation completes before any CPU result mutation or permit issue.
        auto result=NativeControlReturnHandle(new NativeControlReturn(*this,bytes,count));returned_=true;return result;
    }
};
inline NativeControlReturn::NativeControlReturn(const NativeInvocationScope& source,const void* data,uint32_t bytes)
 :target_(source.target_),life_(source.life_),runtime_(source.runtime_),context_(source.context_),routine_(source.routine_),role_(source.role_),
  epoch_(source.epoch_),binding_(source.binding_),entryPc_(source.entryPc_),dispatchNumber_(source.dispatchNumber_),bytes_(bytes),task_(source.task_),
  thread_(source.thread_),function_(source.function_),reads_(source.reads_),readCount_(source.readCount_){std::memcpy(value_.data(),data,bytes);}
inline void NativeControlReturn::validateBeforeActualNativeStore(const ControlTarget& target,R5900Context& context,uint32_t offset,const void* data,uint32_t bytes)const{
    if(!actualNativeInvocation||!life_||!life_->active||&target!=target_.get()||&context!=context_||offset!=32u||bytes!=bytes_||!data||
       std::memcmp(data,value_.data(),bytes)||currentRuntime()!=runtime_||currentContext()!=context_||context_->pc!=entryPc_||
       !ps2ActualGuestExecutionDepth(runtime_)||runtime_->isStopRequested()||target.epoch()!=epoch_||actualOwnerBindingGeneration()!=binding_||
       ps2_sched::currentThread()!=task_||std::this_thread::get_id()!=thread_)
        throw std::invalid_argument("Native scalar permit is stale/substituted/foreign to its actual body return");
    actualNativeInvocation->validate();
    if(actualNativeInvocation->life_.get()!=life_.get()||actualNativeInvocation->function_!=function_||!actualNativeInvocation->returned_)
        throw std::invalid_argument("Native scalar event belongs to another invocation");
}
inline void recordNativeGuardedRead(ControlTarget& target,R5900Context& context,SourceSpace space,uint32_t offset,uint32_t bytes){
    if(actualNativeInvocation)actualNativeInvocation->guardedRead(target,context,space,offset,bytes);
}
// Only source delivery. The authoritative ledger/immutable permit receiver,
// whole native catalogue and numerical routing still require their own proof.
inline constexpr bool CompleteNativeScalarCatalogue=false;
}
