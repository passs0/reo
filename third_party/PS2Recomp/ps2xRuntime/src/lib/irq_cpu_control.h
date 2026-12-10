#pragma once
#include "irq_initializer_lifetime.hpp"
#include "parent_source_failure.h"
void sub_0018D160_0x18d160(uint8_t*,R5900Context*,PS2Runtime*);
#include "source_instruction_origin.hpp"
#include "tools/parallel_gs_backend/resident_geometry/upstream/fresh_context_handoff.hpp"
#include "irq_cpu_original_catalogue.hpp"
#include <atomic>
namespace reo_parent_natural {
class NativeTarget;
class IrqCpuLease final {
    friend class NativeTarget;
    IrqInitializerHandle initializer_;std::shared_ptr<const void> storage_;
    const NativeTarget* issuer_;uint64_t epoch_,binding_;
    std::atomic<bool> active_{true};
    IrqCpuLease(const NativeTarget* issuer,IrqInitializerHandle init,uint64_t epoch,uint64_t binding)
      :initializer_(std::move(init)),storage_(retainActualGuestContextStorage(initializer_->runtime(),initializer_->context())),issuer_(issuer),epoch_(epoch),binding_(binding){}
public:
    IrqCpuLease(const IrqCpuLease&)=delete;
    const IrqInitializerHandle& initializer()const noexcept{return initializer_;}
    const NativeTarget* issuer()const noexcept{return issuer_;}
    uint64_t epoch()const noexcept{return epoch_;}
    void validateOnEe()const{initializer_->validateActualSourceOnEe();if(!active_.load(std::memory_order_acquire)||epoch_==0||binding_!=actualOwnerBindingGeneration()||
        !matchesActualGuestContextStorage(initializer_->runtime(),initializer_->context(),storage_))throw std::invalid_argument("CPU IRQ source lease is ended/foreign/stale");}
    bool activeOnOwner()const noexcept{return active_.load(std::memory_order_acquire);}
};
using IrqCpuLeaseHandle=std::shared_ptr<const IrqCpuLease>;
class IrqCpuControlTarget {
public:
    virtual ~IrqCpuControlTarget()=default;
    virtual CallbackFrameHandle enterOriginalCpuIrqContext(const IrqInitializerHandle&)=0;
    virtual IrqCpuLeaseHandle beginOriginalCpuIrqControl(const IrqInitializerHandle&)=0;
    virtual void readOriginalCpuIrq(const IrqCpuLeaseHandle&,SourceSpace,uint32_t,void*,uint32_t,const reo_source_instrumentation::InstructionOrigin&)=0;
    virtual SourceWritePermit beginOriginalCpuIrqWrite(const IrqCpuLeaseHandle&,SourceSpace,uint32_t,const void*,uint32_t,const reo_source_instrumentation::InstructionOrigin&,bool)=0;
    virtual void endOriginalCpuIrqControl(const IrqCpuLeaseHandle&)=0;
};
inline constexpr bool OriginalCpuIrqControlCoverageImplemented=false;
}
namespace reo_irq_integer {
using namespace reo_parent_natural;
struct SourceLife {std::atomic<bool> active{true};uint64_t instruction=0;};
struct Invocation {IrqCpuLeaseHandle lease;std::shared_ptr<ControlTarget> target;IrqCpuControlTarget* cpu=nullptr;ExplicitSourceWriteTarget* exact=nullptr;};
inline thread_local Invocation* invocation=nullptr;
inline thread_local const IrqInitializer* actualCpuContextAdmission=nullptr;
struct WriteIdentity;
class EntryScope;
inline thread_local EntryScope* entryScope=nullptr;
class EntryScope final {
    friend struct WriteIdentity;
    friend WriteIdentity currentWriteIdentity();
    EntryScope* prior_;Invocation* invocation_;PS2Runtime::RecompiledFunction body_;
    std::shared_ptr<SourceLife> life_=std::make_shared<SourceLife>();
    reo_source_instrumentation::InstructionOrigin origin_{};uint32_t sourceEntry_=0;
    friend void ReoCpuIrq_18d160(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ReoCpuIrq_18dca0(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ReoCpuIrq_1a0d70(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ReoCpuIrq_1a1330(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ReoCpuIrq_103390(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ReoCpuIrq_103000(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ReoCpuIrq_102f08(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ReoCpuIrq_1036a0(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ReoCpuIrq_11d660(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ReoCpuIrq_11d6b8(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ReoCpuIrq_1152a0(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ReoCpuIrq_1143c0(uint8_t*,R5900Context*,PS2Runtime*);
    friend void nativeRet0(uint8_t*,R5900Context*,PS2Runtime*);
    friend void nativePoolPointer(uint8_t*,R5900Context*,PS2Runtime*);
    EntryScope(PS2Runtime* rt,R5900Context* ctx,PS2Runtime::RecompiledFunction body);
public:
    ~EntryScope(){life_->active.store(false,std::memory_order_release);entryScope=prior_;}
    void at(uint32_t pc,uint32_t word);
    const reo_source_instrumentation::InstructionOrigin& origin()const noexcept{return origin_;}
};
struct WriteIdentity final {
    IrqCpuLeaseHandle lease;std::shared_ptr<const SourceLife> life;uint64_t instruction;const EntryScope* issuerScope;
    reo_source_instrumentation::InstructionOrigin origin;bool nativeReturn=false;
    void validateOnEe()const{lease->validateOnEe();if(!life||!life->active.load(std::memory_order_acquire)||life->instruction!=instruction||entryScope!=issuerScope||entryScope->invocation_->lease!=lease)
        throw std::invalid_argument("CPU IRQ write lost original instruction/helper lifetime");}
};
inline WriteIdentity currentWriteIdentity(){if(!entryScope||!invocation)throw std::invalid_argument("CPU IRQ access has no actual original body scope");
    return {invocation->lease,entryScope->life_,entryScope->life_->instruction,entryScope,entryScope->origin_,false};}
PS2Runtime::RecompiledFunction lookupFunction(PS2Runtime&,uint32_t);
inline bool hasFunction(PS2Runtime& runtime,uint32_t pc){return lookupFunction(runtime,pc)!=nullptr;}
inline bool dispatchEntry(uint8_t*,R5900Context&,PS2Runtime&,uint32_t){return false;}
void runOriginalCpuIrq(Invocation&,uint8_t*,PS2Runtime&,R5900Context&);
void invokeFlushCache(PS2Runtime&,R5900Context&);
using FlushCacheReturnReceiver=bool(*)(R5900Context*,uint32_t,const __m128i&);
inline thread_local FlushCacheReturnReceiver actualFlushCacheReturnReceiver=nullptr;
bool tryAuthenticatedFlushCacheReturn(R5900Context*,uint32_t,const __m128i&);
void nativeRet0(uint8_t*,R5900Context*,PS2Runtime*);
void nativePoolPointer(uint8_t*,R5900Context*,PS2Runtime*);
bool integerField(uint32_t at,uint32_t bytes)noexcept;
bool integerWriteShape(uint32_t at,uint32_t bytes,const reo_source_instrumentation::InstructionOrigin&)noexcept;
bool exactNativeReturn(uint32_t at,const void*,uint32_t)noexcept;
bool nativeScopeActive()noexcept;
}
