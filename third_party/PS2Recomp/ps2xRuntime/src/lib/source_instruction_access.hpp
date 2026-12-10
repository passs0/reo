#pragma once
#include "source_instruction_origin.hpp"
#include "parent_source_failure.h"
#include "parent_first_entry.h"
#include "native_control_return.hpp"
#include "instruction_input_evidence.hpp"
#include "irq_cpu_control.h"
#include "tools/parallel_gs_backend/resident_geometry/guarded_source_overlay.hpp"
#include "tools/parallel_gs_backend/resident_geometry/upstream/original_matrix_control.hpp"
#include "tools/parallel_gs_backend/resident_geometry/upstream/original_perspective_control.hpp"
#include "tools/parallel_gs_backend/resident_geometry/upstream/original_viewport_control.hpp"
#include "tools/parallel_gs_backend/resident_geometry/upstream/original_setter_control.hpp"
#include "tools/parallel_gs_backend/resident_geometry/upstream/original_state_packet_control.hpp"
#if __has_include("upstream/original_composition_control.hpp")
#include "upstream/original_composition_control.hpp"
#define REO_SOURCE_COMPOSITION_DISPATCH_PRESENT 1
#endif
#include <bit>
#include <exception>
namespace reo_source_instrumentation {
using namespace reo_parent_natural;
using OwnedSourceFailure=reo_parent_natural::OwnedSourceFailure;
struct SourceAccessCache {std::shared_ptr<ControlTarget> target;TypedSourceWriteTarget* typed=nullptr;ExplicitSourceWriteTarget* exact=nullptr;NativeControlWriteTarget* native=nullptr;CpuInputWriteTarget* cpuInputs=nullptr;const void* ram=nullptr;uint64_t binding=0,epoch=0;};
inline thread_local SourceAccessCache accessCache{};
// Returned while no owner is bound anywhere, which is when the lookup below would find
// no target. Skipping it avoids the thread-local cache on every guarded access.
inline const std::shared_ptr<ControlTarget> unboundTarget{};
inline const std::shared_ptr<ControlTarget>& selectedTarget(const void* ram){
    if(!anyActualOwnerBound())return unboundTarget;
    const uint64_t binding=actualOwnerBindingGeneration();
    if(accessCache.ram!=ram||accessCache.binding!=binding||(accessCache.target&&accessCache.epoch!=accessCache.target->epoch())){
        std::shared_ptr<ControlTarget> target;uint64_t before=0,after=0;do{before=actualOwnerBindingGeneration();target=findActualOwnerTarget(ram);after=actualOwnerBindingGeneration();}while(before!=after);
        SourceAccessCache next;next.target=std::move(target);next.ram=ram;next.binding=after;next.epoch=next.target?next.target->epoch():0;
        if(next.target){next.typed=dynamic_cast<TypedSourceWriteTarget*>(next.target.get());next.exact=dynamic_cast<ExplicitSourceWriteTarget*>(next.target.get());next.native=dynamic_cast<NativeControlWriteTarget*>(next.target.get());next.cpuInputs=dynamic_cast<CpuInputWriteTarget*>(next.target.get());}accessCache=std::move(next);
    }return accessCache.target;
}
inline bool boundOwned(PS2Runtime* runtime){if(!runtime)return false;try{const auto& target=selectedTarget(runtime->memory().getRDRAM());return target&&(target->ownsAnySource()||target->readyForSelection());}catch(...){return true;}}
[[noreturn]] inline void propagateOwnedFailure(PS2Runtime* runtime){
    // Called only within catch. A guest exception handler must not convert an
    // owned-source refusal into an address exception and continue callbacks.
    if(runtime&&boundOwned(runtime)){runtime->requestStop();try{throw;}catch(const OwnedSourceFailure&){throw;}catch(const std::exception& e){throw OwnedSourceFailure(e.what());}catch(...){throw OwnedSourceFailure("Owned source access failed");}}
    throw;
}
inline void rethrowOwnedFailure(PS2Runtime* runtime){reo_parent_natural::rethrowOwnedSourceFailure(runtime);}
class EntryScope final {
    inline static thread_local EntryScope* current_=nullptr;
    EntryScope* previousScope_;PS2Runtime* runtime_;R5900Context* context_;
    std::shared_ptr<FirstEntryInvocation> enrollmentInvocation_;
    AccessScope scope_;InstructionInputScope inputs_;InstructionOrigin previous_;SourceAccessCache priorCache_;NativeInvocationScope* priorNative_;
public:EntryScope(PS2Runtime* runtime,R5900Context* ctx):previousScope_(current_),runtime_(runtime),context_(ctx),scope_(runtime,ctx),inputs_(runtime,ctx),previous_(actualInstructionOrigin),priorCache_(accessCache),priorNative_(actualNativeInvocation){try{actualNativeInvocation=nullptr;
        if(runtime)selectedTarget(runtime->memory().getRDRAM());else accessCache={};
        if(runtime&&ctx&&boundOwned(runtime)&&!ps2ActualGuestExecutionDepth(runtime)){runtime->requestStop();throw OwnedSourceFailure("Source entry lacks genuine guest execution");}actualInstructionOrigin={};current_=this;
        }catch(...){actualNativeInvocation=priorNative_;actualInstructionOrigin=previous_;accessCache=std::move(priorCache_);propagateOwnedFailure(runtime);}
    }
    ~EntryScope(){if(enrollmentInvocation_)enrollmentInvocation_->active_.store(false,std::memory_order_release);current_=previousScope_;actualInstructionOrigin=previous_;accessCache=std::move(priorCache_);actualNativeInvocation=priorNative_;}
    static FirstEntryInvocationHandle retainFirstEntryInvocation(PS2Runtime& runtime,R5900Context& ctx){
        if(!current_||current_->runtime_!=&runtime||current_->context_!=&ctx||
           currentRuntime()!=&runtime||currentContext()!=&ctx||!ps2ActualGuestExecutionDepth(&runtime))
            throw OwnedSourceFailure("First graphics entry lacks the authentic live EntryScope");
        if(!current_->enrollmentInvocation_)current_->enrollmentInvocation_=std::shared_ptr<FirstEntryInvocation>(new FirstEntryInvocation(runtime,ctx,[scope=current_]{
            if(current_!=scope||currentRuntime()!=scope->runtime_||currentContext()!=scope->context_)
                throw OwnedSourceFailure("First graphics capture is not this exact current EntryScope");
        }));
        return current_->enrollmentInvocation_;
    }
    void at(uint32_t pc,uint32_t opcode){
        // The original CPU path needs no per-instruction TLS/shared_ptr work
        // when no owner or explicitly enabled audit consumes the witnesses.
        if(!anySourceWitnessRequired())return;
        actualInstructionOrigin=classifyInstruction(pc,opcode);inputs_.at(pc,opcode);
    }
};
inline bool dispatchEntry(uint8_t* ram,R5900Context& ctx,PS2Runtime& runtime,uint32_t entry){
    // The current real PC is retained for registered continuations. No entry
    // or command is inferred from mutated argument registers.
    try{
        if(actualFirstEntryEnrollmentRequested()){
            if(isActualFirstGraphicsEntry(entry)&&ctx.pc==entry)
                ensureActualFirstGraphicsEntry(ram,ctx,runtime,entry,EntryScope::retainFirstEntryInvocation(runtime,ctx));
        }
        if(entry==0x191280u&&ctx.pc==entry)return reo_gpu_upstream::dispatchOriginal191280(ram,ctx,runtime);
        if(entry==0x196010u&&ctx.pc==entry)return reo_gpu_upstream::dispatchOriginal196010(ram,ctx,runtime);
        if(entry==0x197900u&&ctx.pc==entry)return reo_gpu_upstream::dispatchOriginalStatePacket197900(ram,ctx,runtime);
#ifdef REO_SOURCE_COMPOSITION_DISPATCH_PRESENT
        if(entry==0x18f6a0u&&ctx.pc==entry)return reo_gpu_upstream::dispatchOriginalComposition(ram,ctx,runtime);
#endif
        if(entry==0x18f710u||entry==0x1921b0u||entry==0x18f570u||entry==0x18fdf0u)return reo_gpu_upstream::dispatchOriginalPerspective(ram,ctx,runtime);
        if(entry==0x18f970u||entry==0x18fce0u||entry==0x18f880u||entry==0x18f7e0u||entry==0x197490u)return reo_gpu_upstream::dispatchOriginalViewport(ram,ctx,runtime);
        return false;
    }catch(...){propagateOwnedFailure(&runtime);}
}
template<class T> uint32_t fieldOffset(R5900Context& ctx,const T* field){
    const auto base=reinterpret_cast<uintptr_t>(&ctx),at=reinterpret_cast<uintptr_t>(field);
    if(at<base||at-base>sizeof(ctx)||sizeof(T)>sizeof(ctx)-(at-base))throw std::out_of_range("Actual Context field outside1648 ABI");return uint32_t(at-base);
}
template<class T> T readFieldOwned(R5900Context& ctx,const T* field){
    static_assert(std::is_trivially_copyable_v<T>);const uint32_t at=fieldOffset(ctx,field);
    try{
        auto* runtime=currentRuntime();const auto& target=runtime?selectedTarget(runtime->memory().getRDRAM()):selectedTarget(nullptr);
        if(target&&(target->ownsAnySource()||target->readyForSelection())){
            if(currentContext()!=&ctx||!ps2ActualGuestExecutionDepth(runtime))throw OwnedSourceFailure("Context read lacks actual source scope");
            target->read(SourceSpace::Context,at,sizeof(T),&ctx,ctx.pc);
        }
        T value;std::memcpy(&value,field,sizeof(T));if(target&&(target->ownsAnySource()||target->readyForSelection())){recordNativeGuardedRead(*target,ctx,SourceSpace::Context,at,sizeof(T));recordActualGuardedContextInput(target,ctx,at,&value,sizeof(T));}return value;
    }catch(...){propagateOwnedFailure(currentRuntime());}
}
template<class T> void writeFieldOwned(uint8_t* ram,R5900Context& ctx,T* field,T value,InstructionOrigin origin){
    static_assert(std::is_trivially_copyable_v<T>);const uint32_t at=fieldOffset(ctx,field);
    try{
        const auto& target=selectedTarget(ram);
        if(!target||(!target->ownsAnySource()&&!target->readyForSelection())){std::memcpy(field,&value,sizeof(T));return;}
        if(currentContext()!=&ctx||currentRuntime()!=target->runtimeIdentity()||!ps2ActualGuestExecutionDepth(currentRuntime()))throw OwnedSourceFailure("Context write lacks actual source scope");
        // The typed issuer chooses true CPU-only versus opaque fork policy for
        // separate IRQ/callback contexts. Different identity alone is not RAW.
        auto* typed=accessCache.typed;auto* exact=accessCache.exact;
        if(!typed||!exact)throw OwnedSourceFailure("Owned Context lacks actual typed source/role writer");
        const uint32_t actualPc=ctx.pc;SourceWritePermit permit;
        if(origin.intent==ContextWriteIntent::NumericOrOpaque&&actualInstructionInputs&&accessCache.cpuInputs){auto inputs=actualInstructionInputs->capture(ctx,origin,target);permit=accessCache.cpuInputs->beginGuardedCpuContextWrite(ctx,inputs,at,&value,sizeof(T),origin);}
        else permit=typed->beginTypedSourceWrite(SourceSpace::Context,at,&value,sizeof(T),&ctx,actualPc,origin);
        if(!permit)throw OwnedSourceFailure("Typed Context write failed to issue actual immutable permit");
        try{exact->authorizeSourceWrite(permit,SourceSpace::Context,at,&value,sizeof(T),&ctx,actualPc);std::memcpy(field,permit->data(),sizeof(T));exact->finishSourceWrite(permit,SourceSpace::Context,at,&ctx,actualPc);}
        catch(...){exact->abandonSourceWrite(permit);throw;}
    }catch(...){propagateOwnedFailure(currentRuntime());}
}
// Every generated register/context access passes through these two. While no owner is bound
// the guarded bodies above reduce to the plain copy, so it is done inline here.
template<class T> inline T readField(R5900Context& ctx,const T* field){
    static_assert(std::is_trivially_copyable_v<T>);
    if(!anyActualOwnerBound()){(void)fieldOffset(ctx,field);T value;std::memcpy(&value,field,sizeof(T));return value;}
    return readFieldOwned(ctx,field);
}
template<class T> inline void writeField(uint8_t* ram,R5900Context& ctx,T* field,T value,InstructionOrigin origin=actualInstructionOrigin){
    static_assert(std::is_trivially_copyable_v<T>);
    if(!anyActualOwnerBound()){(void)fieldOffset(ctx,field);std::memcpy(field,&value,sizeof(T));return;}
    writeFieldOwned(ram,ctx,field,value,origin);
}
template<class T> class FieldCell final {
    uint8_t* ram_;R5900Context& ctx_;T* field_;InstructionOrigin origin_;
public:FieldCell(uint8_t* ram,R5900Context& ctx,T* field,InstructionOrigin origin):ram_(ram),ctx_(ctx),field_(field),origin_(origin){}
    FieldCell(const FieldCell&)=delete;T operator=(const FieldCell& other){return *this=T(other);}
    operator T()const{return readField(ctx_,field_);}
    T operator=(T value){writeField(ram_,ctx_,field_,value,origin_);return value;}
    template<class V>T operator|=(V value){return *this=T(T(*this)|value);}template<class V>T operator&=(V value){return *this=T(T(*this)&value);}
    template<class V>T operator^=(V value){return *this=T(T(*this)^value);}template<class V>T operator+=(V value){return *this=T(T(*this)+value);}
    template<class V>T operator-=(V value){return *this=T(T(*this)-value);}template<class V>T operator*=(V value){return *this=T(T(*this)*value);}
    template<class V>T operator/=(V value){return *this=T(T(*this)/value);}template<class V>T operator%=(V value){return *this=T(T(*this)%value);}
    template<class V>T operator<<=(V value){return *this=T(T(*this)<<value);}template<class V>T operator>>=(V value){return *this=T(T(*this)>>value);}
    T operator++(){return *this=T(T(*this)+1);}T operator++(int){T old=*this;*this=T(old+1);return old;}
    T operator--(){return *this=T(T(*this)-1);}T operator--(int){T old=*this;*this=T(old-1);return old;}
};
template<class T> FieldCell<T> cell(uint8_t* ram,R5900Context& ctx,T* field){auto origin=actualInstructionOrigin;
    const auto at=fieldOffset(ctx,field);if(origin.pc&&at==offsetof(R5900Context,pc))origin.intent=ContextWriteIntent::GeneratedPcProgress;
    else if(origin.pc&&(at==offsetof(R5900Context,branch_pc)||at==offsetof(R5900Context,in_delay_slot)))origin.intent=ContextWriteIntent::GeneratedPcProgress;
    return {ram,ctx,field,origin};}
struct ContextAddress {R5900Context* ctx;uint32_t offset,capacity;};
template<class T> ContextAddress address(R5900Context& ctx,T* field){return {&ctx,fieldOffset(ctx,field),sizeof(T)};}
inline void* copyBytes(void* destination,ContextAddress source,size_t bytes){
    if(!destination||bytes>source.capacity)throw std::invalid_argument("Context copy escaped its exact field");
    try{auto* runtime=currentRuntime();const auto& target=runtime?selectedTarget(runtime->memory().getRDRAM()):selectedTarget(nullptr);if(target&&(target->ownsAnySource()||target->readyForSelection())){if(currentContext()!=source.ctx||!ps2ActualGuestExecutionDepth(runtime))throw OwnedSourceFailure("Context bit copy lacks actual source scope");target->read(SourceSpace::Context,source.offset,uint32_t(bytes),source.ctx,source.ctx->pc);}
        std::memcpy(destination,reinterpret_cast<const uint8_t*>(source.ctx)+source.offset,bytes);if(target&&(target->ownsAnySource()||target->readyForSelection())){recordNativeGuardedRead(*target,*source.ctx,SourceSpace::Context,source.offset,uint32_t(bytes));recordActualGuardedContextInput(target,*source.ctx,source.offset,destination,uint32_t(bytes));}return destination;
    }catch(...){propagateOwnedFailure(currentRuntime());}
}
inline void* copyBytes(ContextAddress destination,const void* source,size_t bytes){
    if(!source||bytes>destination.capacity)throw std::invalid_argument("Context copy escaped its exact destination");
    // Field bit copies preserve raw FPR/VU payloads without a host float load.
    auto* runtime=currentRuntime();if(!runtime)throw std::invalid_argument("Context copy lacks actual runtime");
    try{const auto& target=selectedTarget(runtime->memory().getRDRAM());if(target&&(target->ownsAnySource()||target->readyForSelection())){
        if(currentContext()!=destination.ctx||!ps2ActualGuestExecutionDepth(runtime))throw OwnedSourceFailure("Context ingress lacks actual source scope");
        auto* typed=accessCache.typed;auto* exact=accessCache.exact;if(!typed||!exact)throw OwnedSourceFailure("Context RAW ingress lacks actual typed issuer");
        const uint32_t pc=destination.ctx->pc;auto origin=actualInstructionOrigin;SourceWritePermit permit;
        if(actualInstructionInputs&&origin.pc&&accessCache.cpuInputs){auto inputs=actualInstructionInputs->capture(*destination.ctx,origin,target);permit=accessCache.cpuInputs->beginGuardedCpuContextWrite(*destination.ctx,inputs,destination.offset,source,uint32_t(bytes),origin);}
        else permit=typed->beginTypedSourceWrite(SourceSpace::Context,destination.offset,source,uint32_t(bytes),destination.ctx,pc,origin);if(!permit)throw OwnedSourceFailure("Context ingress permit missing");
        try{exact->authorizeSourceWrite(permit,SourceSpace::Context,destination.offset,source,uint32_t(bytes),destination.ctx,pc);std::memcpy(reinterpret_cast<uint8_t*>(destination.ctx)+destination.offset,permit->data(),bytes);exact->finishSourceWrite(permit,SourceSpace::Context,destination.offset,destination.ctx,pc);}catch(...){exact->abandonSourceWrite(permit);throw;}
    }else std::memcpy(reinterpret_cast<uint8_t*>(destination.ctx)+destination.offset,source,bytes);return reinterpret_cast<uint8_t*>(destination.ctx)+destination.offset;
    }catch(...){propagateOwnedFailure(runtime);}
}
inline void* copyBytes(ContextAddress destination,ContextAddress source,size_t bytes){std::vector<uint8_t> captured(bytes);copyBytes(captured.data(),source,bytes);return copyBytes(destination,captured.data(),bytes);}
struct PointerView {bool source=false;SourceSpace space=SourceSpace::Ram;uint32_t at=0;};
inline PointerView actualPointerView(const std::shared_ptr<ControlTarget>& target,R5900Context* ctx,const void* pointer,size_t bytes){
    const auto at=reinterpret_cast<uintptr_t>(pointer);
    if(bytes>UINTPTR_MAX-at)throw OwnedSourceFailure("Native transfer address interval overflow");
    const std::array<std::pair<const void*,uint32_t>,3> banks{{{target->ramIdentity(),0x2000000u},{target->sprIdentity(),0x4000u},{ctx,1648u}}};
    for(unsigned bank=0;bank<3;++bank){if(!banks[bank].first)continue;const auto base=reinterpret_cast<uintptr_t>(banks[bank].first);if(at>=base&&at-base<banks[bank].second){if(bytes>banks[bank].second-(at-base))throw OwnedSourceFailure("Native copy crosses actual bank");return {true,SourceSpace(bank),uint32_t(at-base)};}if(at<base&&bytes>base-at)throw OwnedSourceFailure("Native host copy overlaps an actual source bank");}
    return {};
}
inline void invalidatePreEntryHostDestination(const void* ram,void* destination,size_t bytes){
    if(!ram||!destination||!bytes||!actualFirstEntryEnrollmentRequested())return;
    const auto base=reinterpret_cast<uintptr_t>(ram),at=reinterpret_cast<uintptr_t>(destination);
    if(bytes>UINTPTR_MAX-at)throw std::out_of_range("Pre-entry host copy address overflow");
    const auto begin=std::max(base,at),end=std::min(base+uintptr_t(0x2000000u),at+bytes);
    if(begin<end)invalidateActualPreEntryControlBytes(ram,uint32_t(begin-base),uint32_t(end-begin));
}
inline void* copyBytes(void* destination,const void* source,size_t bytes){
    auto* runtime=currentRuntime();auto* ctx=currentContext();
    try{
        const auto& target=runtime?selectedTarget(runtime->memory().getRDRAM()):selectedTarget(nullptr);
        if(!target||(!target->ownsAnySource()&&!target->readyForSelection())){invalidatePreEntryHostDestination(runtime?runtime->memory().getRDRAM():nullptr,destination,bytes);return std::memcpy(destination,source,bytes);}
        if(!bytes)return destination;
        const auto src=actualPointerView(target,ctx,source,bytes),dst=actualPointerView(target,ctx,destination,bytes);
        if(!src.source&&!dst.source)return std::memcpy(destination,source,bytes);
        if(!ctx||!ps2ActualGuestExecutionDepth(runtime)||!destination||!source||bytes>1024u*1024u)throw OwnedSourceFailure("Native transfer lacks bounded actual source lease");
        if(src.source)target->read(src.space,src.at,uint32_t(bytes),ctx,ctx->pc);
        std::vector<uint8_t> capture(static_cast<const uint8_t*>(source),static_cast<const uint8_t*>(source)+bytes);
        if(dst.source){auto* typed=accessCache.typed;auto* exact=accessCache.exact;if(!typed||!exact)throw OwnedSourceFailure("Native transfer lacks actual typed writer");auto origin=actualInstructionOrigin;origin.intent=ContextWriteIntent::ReviewedRawIngress;
            const uint32_t pc=ctx->pc;auto permit=typed->beginTypedSourceWrite(dst.space,dst.at,capture.data(),uint32_t(bytes),ctx,pc,origin);if(!permit)throw OwnedSourceFailure("Native transfer permit missing");try{exact->authorizeSourceWrite(permit,dst.space,dst.at,capture.data(),uint32_t(bytes),ctx,pc);std::memcpy(destination,permit->data(),bytes);exact->finishSourceWrite(permit,dst.space,dst.at,ctx,pc);}catch(...){exact->abandonSourceWrite(permit);throw;}}
        else std::memcpy(destination,capture.data(),bytes);return destination;
    }catch(...){propagateOwnedFailure(runtime);}
}
inline void* moveBytes(void* destination,const void* source,size_t bytes){if(!boundOwned(currentRuntime())){auto* rt=currentRuntime();invalidatePreEntryHostDestination(rt?rt->memory().getRDRAM():nullptr,destination,bytes);return std::memmove(destination,source,bytes);}return copyBytes(destination,source,bytes);}
inline void* fillBytes(void* destination,int value,size_t bytes){if(!boundOwned(currentRuntime())){auto* rt=currentRuntime();invalidatePreEntryHostDestination(rt?rt->memory().getRDRAM():nullptr,destination,bytes);return std::memset(destination,value,bytes);}if(bytes>1024u*1024u){currentRuntime()->requestStop();throw OwnedSourceFailure("Native fill exceeds bounded transaction");}std::vector<uint8_t> captured(bytes,uint8_t(value));return copyBytes(destination,captured.data(),bytes);}
template<class T> class MemoryCell final {
    T* pointer_;
public:explicit MemoryCell(T* pointer):pointer_(pointer){}
    operator std::remove_cv_t<T>()const{std::remove_cv_t<T> value;copyBytes(&value,pointer_,sizeof(value));return value;}
    std::remove_cv_t<T> operator=(std::remove_cv_t<T> value)requires(!std::is_const_v<T>){copyBytes(pointer_,&value,sizeof(value));return value;}
};
template<class T> MemoryCell<T> memoryCell(T* pointer){return MemoryCell<T>(pointer);}
template<class T> std::remove_cv_t<T> memoryRead(const T* pointer){std::remove_cv_t<T> value;copyBytes(&value,pointer,sizeof(value));return value;}
inline std::string capturedString(const char* pointer,size_t limit=1024u*1024u){
    if(!pointer)return {};std::string value;for(size_t i=0;i<limit;++i){const char byte=memoryRead(pointer+i);if(!byte)return value;value+=byte;}if(boundOwned(currentRuntime())){currentRuntime()->requestStop();throw OwnedSourceFailure("Native string lacks bounded terminator");}throw std::length_error("Native string exceeds capture bound");
}
inline size_t stringLength(const char* pointer){if(!boundOwned(currentRuntime()))return std::strlen(pointer);return capturedString(pointer).size();}
inline int stringCompare(const char* a,const char* b){if(!boundOwned(currentRuntime()))return std::strcmp(a,b);auto left=capturedString(a),right=capturedString(b);return std::strcmp(left.c_str(),right.c_str());}
inline int stringNCompare(const char* a,const char* b,size_t n){if(!boundOwned(currentRuntime()))return std::strncmp(a,b,n);for(size_t i=0;i<n;++i){const auto l=memoryRead(a+i),r=memoryRead(b+i);if(l!=r)return int(uint8_t(l))-int(uint8_t(r));if(!l)return 0;}return 0;}
inline char* stringCopy(char* destination,const char* source){if(!boundOwned(currentRuntime())){auto* rt=currentRuntime();invalidatePreEntryHostDestination(rt?rt->memory().getRDRAM():nullptr,destination,std::strlen(source)+1);return std::strcpy(destination,source);}auto value=capturedString(source);copyBytes(destination,value.c_str(),value.size()+1);return destination;}
inline char* stringNCopy(char* destination,const char* source,size_t n){if(!boundOwned(currentRuntime())){auto* rt=currentRuntime();invalidatePreEntryHostDestination(rt?rt->memory().getRDRAM():nullptr,destination,n);return std::strncpy(destination,source,n);}if(n>1024u*1024u){currentRuntime()->requestStop();throw OwnedSourceFailure("Native string write exceeds transaction bound");}std::vector<char> value(n,0);bool terminated=false;for(size_t i=0;i<n;++i){if(!terminated){value[i]=memoryRead(source+i);terminated=value[i]==0;}}copyBytes(destination,value.data(),n);return destination;}
inline char* stringConcat(char* destination,const char* source){if(!boundOwned(currentRuntime())){auto* rt=currentRuntime();invalidatePreEntryHostDestination(rt?rt->memory().getRDRAM():nullptr,destination+std::strlen(destination),std::strlen(source)+1);return std::strcat(destination,source);}auto prefix=capturedString(destination),suffix=capturedString(source);prefix+=suffix;copyBytes(destination,prefix.c_str(),prefix.size()+1);return destination;}
inline char* stringNConcat(char* destination,const char* source,size_t n){if(!boundOwned(currentRuntime())){auto* rt=currentRuntime();size_t count=0;while(count<n&&source[count])++count;invalidatePreEntryHostDestination(rt?rt->memory().getRDRAM():nullptr,destination+std::strlen(destination),count+1);return std::strncat(destination,source,n);}auto value=capturedString(destination);for(size_t i=0;i<n;++i){const char c=memoryRead(source+i);if(!c)break;value+=c;}copyBytes(destination,value.c_str(),value.size()+1);return destination;}
inline char* stringFindChar(const char* source,int c,bool last){if(!boundOwned(currentRuntime()))return const_cast<char*>(last?std::strrchr(source,c):std::strchr(source,c));auto value=capturedString(source);const char* found=last?std::strrchr(value.c_str(),c):std::strchr(value.c_str(),c);return found?const_cast<char*>(source+(found-value.c_str())):nullptr;}
inline char* stringFind(const char* source,const char* needle){if(!boundOwned(currentRuntime()))return const_cast<char*>(std::strstr(source,needle));auto text=capturedString(source),match=capturedString(needle);const char* found=std::strstr(text.c_str(),match.c_str());return found?const_cast<char*>(source+(found-text.c_str())):nullptr;}
inline bool ownedGuestTransfer(uint8_t* ram,uint32_t destination,uint32_t source,size_t bytes,bool fill=false,uint8_t value=0){
    if(!boundOwned(currentRuntime())){
        if(bytes&&actualFirstEntryEnrollmentRequested()){uint32_t at=0;bool scratch=false;
            if(ps2ResolveGuestPointer(destination,at,scratch)&&!scratch){
                if(bytes>0x2000000u-at)invalidateActualPreEntryControlBytes(ram,0,0x2000000u);
                else invalidateActualPreEntryControlBytes(ram,at,uint32_t(bytes));
            }
        }return false;
    }
    if(!bytes)return true;
    try{const auto& target=selectedTarget(ram);if(!target)throw OwnedSourceFailure("Native guest transfer has no actual bank issuer");
        auto resolve=[&](uint32_t address){uint32_t offset=0;bool scratch=false;if(!ps2ResolveGuestPointer(address,offset,scratch))throw OwnedSourceFailure("Native transfer source is outside actual RAM/SPR");const uint32_t capacity=scratch?0x4000u:0x2000000u;if(offset>=capacity||bytes>capacity-offset)throw OwnedSourceFailure("Owned native wrapped transfer needs an atomic range issuer");return static_cast<uint8_t*>(const_cast<void*>(scratch?target->sprIdentity():target->ramIdentity()))+offset;};
        auto* dst=resolve(destination);if(fill)fillBytes(dst,value,bytes);else copyBytes(dst,resolve(source),bytes);return true;
    }catch(...){propagateOwnedFailure(currentRuntime());}
}
inline void rejectOwnedCpuGraphics(PS2Runtime* runtime){if(boundOwned(runtime)){runtime->requestStop();throw OwnedSourceFailure("Native CPU graphics fallback is outside selected GPU source closure");}}
inline void* copyBytesForBank(const void* actualRam,void* destination,const void* source,size_t bytes){
    try{const auto& target=selectedTarget(actualRam);if(!target||(!target->ownsAnySource()&&!target->readyForSelection()))invalidatePreEntryHostDestination(actualRam,destination,bytes);if(target&&(target->ownsAnySource()||target->readyForSelection())&&(currentRuntime()!=target->runtimeIdentity()||!currentContext()||!ps2ActualGuestExecutionDepth(currentRuntime()))){target->runtimeIdentity()->requestStop();throw OwnedSourceFailure("Native external bank access lacks actual execution/source transaction");}return copyBytes(destination,source,bytes);}catch(...){if(currentRuntime())propagateOwnedFailure(currentRuntime());throw;}
}
template<class T> class BankMemoryCell final {
    const void* ram_;T* pointer_;
public:BankMemoryCell(const void* ram,T* pointer):ram_(ram),pointer_(pointer){}
    operator std::remove_cv_t<T>()const{std::remove_cv_t<T> value;copyBytesForBank(ram_,&value,pointer_,sizeof(value));return value;}
    std::remove_cv_t<T> operator=(std::remove_cv_t<T> value)requires(!std::is_const_v<T>){copyBytesForBank(ram_,pointer_,&value,sizeof(value));return value;}
};
template<class T> BankMemoryCell<T> bankCell(const void* ram,T* pointer){return {ram,pointer};}
template<class T> std::remove_cv_t<T> bankRead(const void* ram,const T* pointer){std::remove_cv_t<T> value;copyBytesForBank(ram,&value,pointer,sizeof(value));return value;}
inline size_t fileWrite(const void* source,size_t size,size_t count,FILE* file){if(!boundOwned(currentRuntime()))return std::fwrite(source,size,count,file);if(size&&count>1024u*1024u/size){currentRuntime()->requestStop();throw OwnedSourceFailure("Native file transfer exceeds source transaction bound");}std::vector<uint8_t> captured(size*count);copyBytes(captured.data(),source,captured.size());return std::fwrite(captured.data(),size,count,file);}
inline size_t fileRead(void* destination,size_t size,size_t count,FILE* file){if(!boundOwned(currentRuntime())){auto* rt=currentRuntime();if(size&&count>SIZE_MAX/size){if(rt)invalidateActualPreEntryControlBytes(rt->memory().getRDRAM(),0,0x2000000u);}else invalidatePreEntryHostDestination(rt?rt->memory().getRDRAM():nullptr,destination,size*count);return std::fread(destination,size,count,file);}if(size&&count>1024u*1024u/size){currentRuntime()->requestStop();throw OwnedSourceFailure("Native file transfer exceeds source transaction bound");}const size_t bytes=size*count;if(!bytes)return 0;
    try{auto* runtime=currentRuntime();auto* ctx=currentContext();const auto& target=selectedTarget(runtime->memory().getRDRAM());const auto view=actualPointerView(target,ctx,destination,bytes);if(view.source)target->beforeUnknownWrite(view.space,view.at,uint32_t(bytes),ctx,ctx?ctx->pc:0);
        // fread may write a partial last item while returning only full items.
        // Capturing the coherent destination preserves those untouched bytes.
        std::vector<uint8_t> captured(bytes);copyBytes(captured.data(),destination,bytes);const size_t items=std::fread(captured.data(),size,count,file);copyBytes(destination,captured.data(),bytes);return items;
    }catch(...){propagateOwnedFailure(currentRuntime());}
}
inline void writeMaskedVector(uint8_t* ram,R5900Context& ctx,ContextAddress destination,__m128 value,__m128 mask){
    if(destination.ctx!=&ctx||destination.capacity!=16)throw std::invalid_argument("Masked vector destination escaped actual Context");
    const unsigned lanes=unsigned(_mm_movemask_ps(mask));const auto& target=selectedTarget(ram);
    try{
        // Preflight every selected lane before mutating the first lane. No old
        // unselected CPU word is read or written by the destination blend.
        if(target&&(target->ownsAnySource()||target->readyForSelection()))for(unsigned lane=0;lane<4;++lane)if(lanes&(1u<<lane))target->beforeUnknownWrite(SourceSpace::Context,destination.offset+lane*4,4,&ctx,ctx.pc);
        std::array<uint32_t,4> bits;std::memcpy(bits.data(),&value,16);
        for(unsigned lane=0;lane<4;++lane)if(lanes&(1u<<lane))writeField(ram,ctx,reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(&ctx)+destination.offset+lane*4),bits[lane]);
    }catch(...){propagateOwnedFailure(currentRuntime());}
}
inline R5900Context checkedSnapshot(R5900Context& ctx,PS2Runtime* runtime=currentRuntime()){try{const auto& target=runtime?selectedTarget(runtime->memory().getRDRAM()):selectedTarget(nullptr);if(target&&(target->ownsAnySource()||target->readyForSelection())){if(currentRuntime()!=runtime||currentContext()!=&ctx||!ps2ActualGuestExecutionDepth(runtime))throw OwnedSourceFailure("Context clone lacks genuine guarded source scope");target->read(SourceSpace::Context,0,sizeof(ctx),&ctx,ctx.pc);}return ctx;}catch(...){propagateOwnedFailure(runtime);}}
template<class T>T sourceGprRead(R5900Context* ctx,unsigned reg){if(reg>=32)throw std::out_of_range("Source GPR index");if(!reg)return T{};return readField(*ctx,reinterpret_cast<const T*>(&ctx->r[reg]));}
// The architectural zero register suppresses evaluation of the Context
// operand, just as the original conditional macro does. The register expression
// is evaluated once; the Context expression is evaluated once only if nonzero.
template<class T,class ContextFactory>constexpr T sourceGprReadLazy(ContextFactory&& context,unsigned reg){if(reg>=32)throw std::out_of_range("Source GPR index");if(!reg)return T{};return sourceGprRead<T>(context(),reg);}
template<class T>void sourceGprWrite(uint8_t* ram,R5900Context* ctx,unsigned reg,T value){if(reg>=32)throw std::out_of_range("Source GPR index");if(reg)writeField(ram,*ctx,reinterpret_cast<T*>(&ctx->r[reg]),value);}
inline uint32_t nativeRegU32(const R5900Context* ctx,int reg){if(reg<0||reg>=32)return 0;return sourceGprRead<uint32_t>(const_cast<R5900Context*>(ctx),unsigned(reg));}
inline void nativeReturnU32(R5900Context* ctx,uint32_t value){
    auto* runtime=currentRuntime();const __m128i bits=_mm_set_epi64x(0,int64_t(int32_t(value)));
    if(reo_irq_integer::actualFlushCacheReturnReceiver&&reo_irq_integer::actualFlushCacheReturnReceiver(ctx,value,bits))return;
    try{const auto& target=runtime?selectedTarget(runtime->memory().getRDRAM()):selectedTarget(nullptr);
        if(target&&(target->ownsAnySource()||target->readyForSelection())&&actualNativeInvocation){
            auto* native=accessCache.native;auto* exact=accessCache.exact;if(!native||!exact)throw OwnedSourceFailure("Native return lacks authenticated ledger/permit receiver");
            const uint32_t pc=ctx->pc;auto event=actualNativeInvocation->captureReturn(*ctx,&bits,sizeof(bits));
            auto permit=native->beginAuthenticatedNativeControlWrite(*ctx,event,32u,&bits,sizeof(bits));
            if(!permit)throw OwnedSourceFailure("Native body did not receive its exact scalar return permit");
            try{exact->authorizeSourceWrite(permit,SourceSpace::Context,32u,&bits,sizeof(bits),ctx,pc);std::memcpy(&ctx->r[2],permit->data(),sizeof(bits));exact->finishSourceWrite(permit,SourceSpace::Context,32u,ctx,pc);}
            catch(...){exact->abandonSourceWrite(permit);throw;}return;
        }
        writeField(runtime?runtime->memory().getRDRAM():nullptr,*ctx,&ctx->r[2],bits,{ctx->pc,0,ContextWriteIntent::GenuineScalarControl});
    }catch(...){propagateOwnedFailure(runtime);}
}
inline void nativeReturnU64(R5900Context* ctx,uint64_t value){auto* runtime=currentRuntime();const std::array<__m128i,2> bits{_mm_set_epi64x(0,int64_t(value)),_mm_set_epi64x(0,int64_t(uint32_t(value>>32)))};writeField(runtime?runtime->memory().getRDRAM():nullptr,*ctx,reinterpret_cast<std::array<__m128i,2>*>(&ctx->r[2]),bits,{ctx->pc,0,ContextWriteIntent::GenuineScalarControl});}
static_assert(sizeof(R5900Context)==1648);
}
#define REO_SOURCE_READ(C,F) reo_source_instrumentation::readField(*(C),&(F))
#define REO_SOURCE_WRITE(R,C,F) reo_source_instrumentation::cell((R),*(C),&(F))
#define REO_SOURCE_ADDRESS(C,F) reo_source_instrumentation::address(*(C),&(F))
#undef GPR_U32
#undef GPR_S32
#undef GPR_U64
#undef GPR_S64
#undef GPR_VEC
#undef SET_GPR_U32
#undef SET_GPR_S32
#undef SET_GPR_U64
#undef SET_GPR_S64
#undef SET_GPR_VEC
#define GPR_U32(C,R) reo_source_instrumentation::sourceGprReadLazy<uint32_t>([&](){return (C);},(R))
#define GPR_S32(C,R) reo_source_instrumentation::sourceGprReadLazy<int32_t>([&](){return (C);},(R))
#define GPR_U64(C,R) reo_source_instrumentation::sourceGprReadLazy<uint64_t>([&](){return (C);},(R))
#define GPR_S64(C,R) reo_source_instrumentation::sourceGprReadLazy<int64_t>([&](){return (C);},(R))
#define GPR_VEC(C,R) reo_source_instrumentation::sourceGprReadLazy<__m128i>([&](){return (C);},(R))
#define SET_GPR_U32(C,R,V) do{const unsigned reo_reg=(R);if(reo_reg)reo_source_instrumentation::sourceGprWrite(rdram,C,reo_reg,(uint64_t)(int64_t)(int32_t)(V));}while(0)
#define SET_GPR_S32(C,R,V) SET_GPR_U32(C,R,V)
#define SET_GPR_U64(C,R,V) do{const unsigned reo_reg=(R);if(reo_reg)reo_source_instrumentation::sourceGprWrite(rdram,C,reo_reg,(uint64_t)(V));}while(0)
#define SET_GPR_S64(C,R,V) SET_GPR_U64(C,R,V)
#define SET_GPR_VEC(C,R,V) do{const unsigned reo_reg=(R);if(reo_reg)reo_source_instrumentation::sourceGprWrite(rdram,C,reo_reg,(__m128i)(V));}while(0)
#define getRegU32(C,R) reo_source_instrumentation::nativeRegU32(C,R)
#define setReturnU32(C,V) reo_source_instrumentation::nativeReturnU32(C,V)
#define setReturnS32(C,V) reo_source_instrumentation::nativeReturnU32(C,(uint32_t)(int32_t)(V))
#define setReturnU64(C,V) reo_source_instrumentation::nativeReturnU64(C,V)
