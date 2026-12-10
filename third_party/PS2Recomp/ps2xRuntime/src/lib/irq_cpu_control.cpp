#include "irq_cpu_original_access.hpp"
#include "ps2_recompiled_functions.h"
#include "Kernel/Syscalls/Thread.h"
extern PS2Runtime::RecompiledFunction reoActualIrqIntegerRet0Identity()noexcept;
extern PS2Runtime::RecompiledFunction reoActualPoolResolverPassthroughIdentity()noexcept;
namespace reo_irq_integer {
namespace {
enum class NativeKind {None,Ret0,FlushCache26,PoolPointer};
thread_local NativeKind nativeKind=NativeKind::None;
thread_local PS2Runtime::RecompiledFunction actualNativeFunction=nullptr;
thread_local uint32_t retainedPoolOperand=0;
class NativeCall {
    NativeKind previous_;PS2Runtime::RecompiledFunction priorFunction_;
public:NativeCall(NativeKind kind,PS2Runtime::RecompiledFunction fn):previous_(nativeKind),priorFunction_(actualNativeFunction){
    if(!invocation||!fn)throw std::invalid_argument("CPU IRQ native source lacks original invocation/function");invocation->lease->validateOnEe();nativeKind=kind;actualNativeFunction=fn;}
    ~NativeCall(){nativeKind=previous_;actualNativeFunction=priorFunction_;}
};
struct Body {uint32_t entry;PS2Runtime::RecompiledFunction original,integer;};
const Body bodies[]{
{0x18d160u,&::sub_0018D160_0x18d160,&ReoCpuIrq_18d160},
{0x18dca0u,&::sub_0018DCA0_0x18dca0,&ReoCpuIrq_18dca0},
{0x1a0d70u,&::sub_001A0D70_0x1a0d70,&ReoCpuIrq_1a0d70},
{0x1a1330u,&::sub_001A1330_0x1a1330,&ReoCpuIrq_1a1330},
{0x103390u,&::sub_00103390_0x103390,&ReoCpuIrq_103390},
{0x103000u,&::sub_00103000_0x103000,&ReoCpuIrq_103000},
{0x102f08u,&::sub_00102F08_0x102f08,&ReoCpuIrq_102f08},
{0x1036a0u,&::sub_001036A0_0x1036a0,&ReoCpuIrq_1036a0},
{0x11d660u,&::sub_0011D660_0x11d660,&ReoCpuIrq_11d660},
{0x11d6b8u,&::sub_0011D6B8_0x11d6b8,&ReoCpuIrq_11d6b8},
{0x1152a0u,&::sub_001152A0_0x1152a0,&ReoCpuIrq_1152a0},
{0x1143c0u,&::sub_001143C0_0x1143c0,&ReoCpuIrq_1143c0},
};
}
bool integerField(uint32_t at,uint32_t bytes)noexcept{
    if(!bytes||bytes>16u)return false;
    if(at<512u)return at/16u==(at+bytes-1u)/16u;
    return (at==offsetof(R5900Context,pc)&&bytes==4u)||(at==offsetof(R5900Context,branch_pc)&&bytes==4u)||
        (at==offsetof(R5900Context,in_delay_slot)&&bytes==1u)||(at==offsetof(R5900Context,cop0_status)&&bytes==4u);
}
bool integerWriteShape(uint32_t at,uint32_t bytes,const reo_source_instrumentation::InstructionOrigin& o)noexcept{
    if(!integerField(at,bytes)||!site(o.pc,o.word))return false;
    if(at==offsetof(R5900Context,pc)||at==offsetof(R5900Context,branch_pc)||at==offsetof(R5900Context,in_delay_slot))return true;
    if(at==offsetof(R5900Context,cop0_status))return o.word==0x42000038u||o.word==0x42000039u;
    const uint32_t op=o.word>>26u,rs=(o.word>>21u)&31u,rt=(o.word>>16u)&31u,rd=(o.word>>11u)&31u,fn=o.word&63u;
    const uint32_t reg=at/16u;if(reg==0u||at%16u!=0u)return false;
    if(op==3u)return reg==31u&&bytes<=8u;
    if(op==0u)return reg==rd&&fn!=8u&&bytes<=8u;
    if(op==0x1cu)return reg==rd&&bytes==16u; // Exact original integer PCPYLD.
    if(op==0x10u)return rs==0u&&reg==rt&&bytes<=8u; // Exact MFC0 control read.
    if(op==0x1eu)return reg==rt&&bytes==16u; // Only guarded literal/IRQ stack input.
    if((op>=8u&&op<=15u)||(op>=0x20u&&op<=0x27u)||op==0x37u||op==0x19u)return reg==rt&&bytes<=8u;
    return false;
}
PS2Runtime::RecompiledFunction lookupFunction(PS2Runtime& runtime,uint32_t pc){
    if(!invocation)throw std::invalid_argument("IRQ original helper lookup has no sealed invocation");invocation->lease->validateOnEe();
    const auto actual=runtime.lookupFunction(pc);if(pc==0x18dca0u&&actual==reoActualPoolResolverPassthroughIdentity())return &nativePoolPointer;const auto ret0=reoActualIrqIntegerRet0Identity();
    if((pc==0x1036a0u||pc==0x116848u)&&ret0&&actual==ret0)return &nativeRet0;
    uint32_t entry=pc;for(const auto& s:sites)if(s.pc==pc){entry=s.entry;break;}
    for(const auto& body:bodies)if(body.entry==entry){if(actual!=body.original)throw std::runtime_error("IRQ helper changed exact registered original function identity");return body.integer;}
    throw std::runtime_error("IRQ helper/continuation is outside reviewed integer source closure");
}
EntryScope::EntryScope(PS2Runtime* rt,R5900Context* ctx,PS2Runtime::RecompiledFunction body)
 :prior_(entryScope),invocation_(invocation),body_(body){
    if(!rt||!ctx||!invocation_||&invocation_->lease->initializer()->runtime()!=rt||&invocation_->lease->initializer()->context()!=ctx||lookupFunction(*rt,ctx->pc)!=body_)
        throw std::invalid_argument("IRQ body lacks actual private integer implementation/registered source");
    invocation_->lease->validateOnEe();entryScope=this;
    try{if(body_==&nativeRet0||body_==&nativePoolPointer){if((body_==&nativeRet0&&nativeKind!=NativeKind::Ret0)||(body_==&nativePoolPointer&&nativeKind!=NativeKind::PoolPointer))throw std::invalid_argument("IRQ ret0 copy has no exact native helper contract");origin_={ctx->pc,0,reo_source_instrumentation::ContextWriteIntent::GenuineScalarControl};}
        else{const Site* first=nullptr;for(const auto& s:sites)if(s.pc==ctx->pc){first=&s;break;}if(!first)throw std::invalid_argument("IRQ original body has no exact first instruction");sourceEntry_=first->entry;at(first->pc,first->word);}}
    catch(...){entryScope=prior_;throw;}
}
void EntryScope::at(uint32_t pc,uint32_t word){
    const auto* original=site(pc,word);if(entryScope!=this||!invocation_||!original||original->entry!=sourceEntry_)throw std::invalid_argument("IRQ instruction is not its unchanged original integer source");
    if(life_->instruction==UINT64_MAX)throw std::overflow_error("IRQ integer instruction lifetime exhausted");++life_->instruction;
    origin_={pc,word,reo_source_instrumentation::ContextWriteIntent::GenuineScalarControl};uint32_t actual=0;
    invocation_->cpu->readOriginalCpuIrq(invocation_->lease,SourceSpace::Ram,pc,&actual,4u,origin_);
    if(actual!=word)throw std::runtime_error("IRQ integer opcode differs from genuine original RAM source");
}
bool nativeScopeActive()noexcept{return invocation&&entryScope&&nativeKind!=NativeKind::None&&actualNativeFunction;}
bool exactNativeReturn(uint32_t at,const void* value,uint32_t bytes)noexcept{
    if(!nativeScopeActive()||!value)return false;
    if(at==32u&&bytes==16u&&nativeKind==NativeKind::PoolPointer&&actualNativeFunction==reoActualPoolResolverPassthroughIdentity()){const __m128i expected=_mm_set_epi64x(0,int64_t(int32_t(retainedPoolOperand)));return std::memcmp(value,&expected,16u)==0;}
    if(at==32u&&bytes==16u){const std::array<uint8_t,16> zero{};if(std::memcmp(value,zero.data(),16u))return false;
        return (nativeKind==NativeKind::Ret0&&actualNativeFunction==reoActualIrqIntegerRet0Identity())||
            (nativeKind==NativeKind::FlushCache26&&actualNativeFunction==&ps2_syscalls::FlushCache&&entryScope->origin().pc==0x1143c4u&&entryScope->origin().word==0xcu);}
    if(((nativeKind==NativeKind::Ret0&&actualNativeFunction==reoActualIrqIntegerRet0Identity())||(nativeKind==NativeKind::PoolPointer&&actualNativeFunction==reoActualPoolResolverPassthroughIdentity()))&&at==offsetof(R5900Context,pc)&&bytes==4u){
        uint32_t expected;std::memcpy(&expected,&invocation->lease->initializer()->context().r[31],4u);return std::memcmp(value,&expected,4u)==0;}
    return false;
}
void nativeRet0(uint8_t*,R5900Context* ctx,PS2Runtime* runtime){
    const uint32_t entry=ctx->pc;const auto actual=runtime->lookupFunction(entry);
    if((entry!=0x1036a0u&&entry!=0x116848u)||actual!=reoActualIrqIntegerRet0Identity())throw std::invalid_argument("IRQ ret0 is not the exact existing SDK arm");
    NativeCall source(NativeKind::Ret0,actual);EntryScope body(runtime,ctx,&nativeRet0);
    // Exact copied native body: a full blind v0 zero and original low32 RA.
    const __m128i zero=_mm_setzero_si128();writeField(*ctx,&ctx->r[2],zero,true);
    const uint32_t ra=gpr<uint32_t>(ctx,31u);writeField(*ctx,&ctx->pc,ra,true);
}
void nativePoolPointer(uint8_t*,R5900Context* ctx,PS2Runtime* runtime){
    if(!invocation||!entryScope||ctx->pc!=0x18dca0u||runtime->lookupFunction(ctx->pc)!=reoActualPoolResolverPassthroughIdentity()||entryScope->origin().pc!=0x18d210u||entryScope->origin().word!=0x8c44000cu)throw std::invalid_argument("IRQ pool passthrough lacks actual original pointer load/call body");
    uint32_t selector=0,input=0;const auto caller=entryScope->origin();
    invocation->cpu->readOriginalCpuIrq(invocation->lease,SourceSpace::Ram,0x29fdb4u,&selector,4u,caller);if(selector>1u)throw std::invalid_argument("IRQ pool selector exceeds two genuine ring fields");
    invocation->cpu->readOriginalCpuIrq(invocation->lease,SourceSpace::Ram,0x29f6fcu+selector*4u,&input,4u,caller);if(input!=gpr<uint32_t>(ctx,4u))throw std::invalid_argument("IRQ pool native operand differs from retained completed pointer writer");
    NativeCall source(NativeKind::PoolPointer,reoActualPoolResolverPassthroughIdentity());retainedPoolOperand=input;EntryScope body(runtime,ctx,&nativePoolPointer);
    const __m128i result=_mm_set_epi64x(0,int64_t(int32_t(input)));writeField(*ctx,&ctx->r[2],result,true);const uint32_t ra=gpr<uint32_t>(ctx,31u);writeField(*ctx,&ctx->pc,ra,true);
}
void invokeFlushCache(PS2Runtime& rt,R5900Context& ctx){
    if(!invocation||!entryScope||entryScope->origin().pc!=0x1143c4u||entryScope->origin().word!=0xcu||
       gpr<uint32_t>(&ctx,3u)!=uint32_t(-0x1a))throw std::invalid_argument("IRQ syscall is not exact original FlushCache26");
    NativeCall source(NativeKind::FlushCache26,&ps2_syscalls::FlushCache);
    struct ReturnReceiver{FlushCacheReturnReceiver prior=actualFlushCacheReturnReceiver;ReturnReceiver(){actualFlushCacheReturnReceiver=&tryAuthenticatedFlushCacheReturn;}~ReturnReceiver(){actualFlushCacheReturnReceiver=prior;}} receiver;
    ps2_syscalls::FlushCache(rt.memory().getRDRAM(),&ctx,&rt);
}
bool tryAuthenticatedFlushCacheReturn(R5900Context* ctx,uint32_t value,const __m128i& bits){
    if(nativeKind!=NativeKind::FlushCache26)return false;
    if(!invocation||ctx!=&invocation->lease->initializer()->context()||value!=0u||!exactNativeReturn(32u,&bits,16u))throw std::invalid_argument("IRQ FlushCache return is outside authored KE_OK body contract");
    writeField(*ctx,&ctx->r[2],bits,true);return true;
}
void runOriginalCpuIrq(Invocation& source,uint8_t* ram,PS2Runtime& runtime,R5900Context& ctx){
    if(!source.lease||!source.target||!source.cpu||!source.exact||ram!=runtime.memory().getRDRAM())throw std::invalid_argument("Incomplete authentic original CPU IRQ invocation");
    auto* prior=invocation;invocation=&source;try{
        source.lease->validateOnEe();for(uint32_t steps=0;ctx.pc!=0u;++steps){
            if(steps>=16384u||runtime.isStopRequested())throw std::runtime_error("IRQ integer source stopped or exceeded bounded continuation count");
            auto step=lookupFunction(runtime,ctx.pc);step(ram,&ctx,&runtime);
        }
        source.lease->validateOnEe();invocation=prior;
    }catch(...){invocation=prior;throwOwnedSourceFailure(&runtime);}
}
} // namespace reo_irq_integer
