#pragma once
#include "ps2_runtime.h"
#include "resident_vif_commands.h"
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace reo_parent_natural {
enum class SourceSpace:uint8_t {Ram,Spr,Context};
struct Coverage {
    bool bothParentBodies=false,beforeFastSpecialBulk=false,directContextAndCopies=false;
    bool reviewedRawWriterCatalogue=false,gpuUpstreamInputs=false;
    bool protectedInputsAndContextDuringGuestRelease=false,actualFifoAndReturnReceipt=false;
    bool typedDmaParserAndLiteralCoverage=false,ownerStopAndContextHandoff=false;
    bool complete()const noexcept{return bothParentBodies&&beforeFastSpecialBulk&&directContextAndCopies&&
        reviewedRawWriterCatalogue&&gpuUpstreamInputs&&protectedInputsAndContextDuringGuestRelease&&
        actualFifoAndReturnReceipt&&typedDmaParserAndLiteralCoverage&&ownerStopAndContextHandoff;}
};
struct Site {
    enum class Kind:uint8_t {ScalarControl,RawAsset};
    uint32_t pc=0,word=0,begin=0,bytes=0;
    SourceSpace space=SourceSpace::Ram;Kind kind=Kind::ScalarControl;
};
struct Configuration {
    bool requested=false;
    // Cold upload/history adoption only; never enables numerical selection.
    bool authenticColdComponentEnrollment=false;
    // Zero disables the one-shot authentic first-entry GPU component.
    uint32_t authenticColdSetterCommand=0;
    uint32_t authenticColdComponentEntry=0;
    PS2Runtime::RecompiledFunction authenticColdComponentBody=nullptr;
    PS2Runtime* actualRuntime=nullptr;
    Coverage coverage{};
    // Reviewed exact source sites only. No arithmetic-result classification
    // inferred from value equality or from an instruction class alone.
    std::vector<Site> rawSites;
};
class OriginHandle {
protected: OriginHandle()=default;
public: virtual ~OriginHandle()=default;
    virtual uint32_t bytes()const noexcept=0;
};
using Origins=std::shared_ptr<const OriginHandle>;
class ControlTarget {
public:
    virtual ~ControlTarget()=default;
    virtual const void* ramIdentity()const noexcept=0;
    virtual const void* sprIdentity()const noexcept=0;
    virtual R5900Context* contextIdentity()const noexcept=0;
    virtual PS2Runtime* runtimeIdentity()const noexcept=0;
    virtual uint64_t epoch()const noexcept=0;
    virtual bool readyForSelection()const noexcept=0;
    virtual bool ownsAnySource()const noexcept=0;
    virtual void requireHealthy()const=0;
    virtual void beforeAllocator(uint8_t*,R5900Context&,PS2Runtime&)=0;
    virtual bool atAllocatorReturn(uint8_t*,R5900Context&,PS2Runtime&)=0;
    virtual void read(SourceSpace,uint32_t,uint32_t,R5900Context*,uint32_t)=0;
    virtual void beforeUnknownWrite(SourceSpace,uint32_t,uint32_t,R5900Context*,uint32_t)=0;
    virtual void prepareRawWrite(SourceSpace,uint32_t,const void*,uint32_t,R5900Context*,uint32_t)=0;
    virtual void completedRawWrite(SourceSpace,uint32_t,uint32_t,R5900Context*,uint32_t)=0;
    virtual Origins emptyOrigins()const=0;
    virtual Origins sliceOrigins(const Origins&,uint32_t,uint32_t)const=0;
    virtual Origins concatOrigins(const Origins&,const Origins&)const=0;
    virtual void appendParser(std::vector<uint8_t>&,Origins&,uint32_t,uint32_t,bool)=0;
    virtual void bindParser(const uint8_t*,uint32_t,const Origins&)=0;
    virtual Origins beginParser(const uint8_t*,uint32_t)=0;
    virtual void requireRaw(const Origins&,uint32_t,uint32_t)const=0;
    virtual bool hasOpaque(const Origins&,uint32_t,uint32_t)const=0;
    virtual reo_resident_live::Operation opaqueUnpack(const Origins&,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t)=0;
};
// Implemented beside the existing GS FIFO. Owner work never calls guest code;
// T1 waits create a private immutable control ticket, not a guest commit.
class OwnerRequest {
public:virtual ~OwnerRequest()=default;virtual bool ready()const noexcept=0;virtual void wait()=0;
};
std::shared_ptr<OwnerRequest> requestActualOwnerControl(uint64_t,const std::function<void(ControlTarget&)>&);
void runActualOwnerControl(uint64_t,const std::function<void(ControlTarget&)>&);

// Binding is issued and withdrawn by the actual cold owner. Expired owned
// targets remain tombstones; late CPU accesses cannot silently lose guards.
void installActualOwnerTarget(const std::shared_ptr<ControlTarget>&);
uint64_t issueActualColdSession(); // Called by actual owner only at a new cold construction.
void stopActualOwnerTarget(const std::shared_ptr<ControlTarget>&);
std::shared_ptr<ControlTarget> findActualOwnerTarget(const void* ram);
uint64_t actualOwnerBindingGeneration()noexcept;
// Number of bound owners, tombstones included; written only under the registry lock.
// Zero means every lookup yields no target, so per-access guards may take the plain path.
extern std::atomic<size_t> actualOwnerBindingCount;
inline bool anyActualOwnerBound()noexcept{return actualOwnerBindingCount.load(std::memory_order_acquire)!=0;}
// Configured before guest execution. Instruction/store witnesses have no
// consumer while neither a source owner nor the first-entry audit is active.
// The owner count includes tombstones; stopping an owner never drops guards.
extern std::atomic<bool> actualFirstEntryEnrollmentFlag;
inline bool anySourceWitnessRequired()noexcept{
    return anyActualOwnerBound()||actualFirstEntryEnrollmentFlag.load(std::memory_order_acquire);
}
class AccessScope final {
    PS2Runtime* priorRuntime_;R5900Context* priorContext_;
    std::shared_ptr<ControlTarget> priorCachedTarget_;const void* priorCachedRam_=nullptr;uint64_t priorCachedGeneration_=0,priorCachedEpoch_=0;
public:
    AccessScope(PS2Runtime*,R5900Context*);~AccessScope();
    AccessScope(const AccessScope&)=delete;AccessScope& operator=(const AccessScope&)=delete;
};
PS2Runtime* currentRuntime()noexcept;
R5900Context* currentContext()noexcept;

Origins parserBegin(const void*,const uint8_t*,uint32_t);
Origins parserSlice(const void*,const Origins&,uint32_t,uint32_t);
Origins parserConcat(const void*,const Origins&,const Origins&);
void parserRequireRaw(const void*,const Origins&,uint32_t,uint32_t);
bool parserHasOpaque(const void*,const Origins&,uint32_t,uint32_t);
bool parserOpaqueUnpack(PS2Memory&,const Origins&,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
bool appendActualParserBytes(const void*,std::vector<uint8_t>&,Origins&,uint32_t,uint32_t,bool);
void bindActualParserBytes(const void*,const uint8_t*,uint32_t,const Origins&);
} // namespace reo_parent_natural

// Concrete definitions are in parent_natural_dispatch.cpp. Guarded TUs do not
// depend on unresolved external hook declarations in this successor.
void ReoNaturalBeforeActualAllocator(uint8_t*,R5900Context&,PS2Runtime&);
bool ReoNaturalAtActualAllocatorReturn(uint8_t*,R5900Context&,PS2Runtime&);
void ps2ParentBeforeFastRead(const void*,uint32_t,uint32_t);
void ps2ParentBeforeFastWrite(const void*,uint32_t,uint32_t);
void ps2ParentBeforeScratchpadRead(const void*,uint32_t,uint32_t);
void ps2ParentBeforeScratchpadWrite(const void*,uint32_t,uint32_t);
void ps2ParentBeforeContextRead(R5900Context*,uint32_t,uint32_t);
void ps2ParentBeforeUnknownContextWrite(R5900Context*,uint32_t,uint32_t);
void ps2ParentPrepareFastWrite(const void*,uint32_t,const void*,uint32_t);
void ps2ParentCompleteFastWrite(const void*,uint32_t,uint32_t);
void ps2ParentPrepareContextWrite(R5900Context*,uint32_t,const void*,uint32_t);
void ps2ParentCompleteContextWrite(R5900Context*,uint32_t,uint32_t);
