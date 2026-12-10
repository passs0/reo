#pragma once
#include "irq_cpu_control.h"
#include <type_traits>
namespace reo_irq_integer {
inline uint32_t fieldOffset(R5900Context& c,const void* p,uint32_t bytes){auto at=reinterpret_cast<uintptr_t>(p)-reinterpret_cast<uintptr_t>(&c);if(at>sizeof(c)||bytes>sizeof(c)-at)throw std::out_of_range("CPU IRQ field outside actual Context");return uint32_t(at);}
template<class T>T readField(R5900Context& ctx,const T* field){if(!invocation||!entryScope)throw std::runtime_error("CPU IRQ Context read lacks original scope");T value{};invocation->cpu->readOriginalCpuIrq(invocation->lease,SourceSpace::Context,fieldOffset(ctx,field,sizeof(T)),&value,sizeof(T),entryScope->origin());return value;}
template<class T>void writeField(R5900Context& ctx,T* field,T value,bool native=false){if(!invocation||!entryScope)throw std::runtime_error("CPU IRQ Context write lacks original scope");const auto origin=entryScope->origin();const uint32_t at=fieldOffset(ctx,field,sizeof(T)),pc=ctx.pc;
    auto permit=invocation->cpu->beginOriginalCpuIrqWrite(invocation->lease,SourceSpace::Context,at,&value,sizeof(T),origin,native);
    try{invocation->exact->authorizeSourceWrite(permit,SourceSpace::Context,at,&value,sizeof(T),&ctx,pc);std::memcpy(field,permit->data(),sizeof(T));invocation->exact->finishSourceWrite(permit,SourceSpace::Context,at,&ctx,pc);}catch(...){invocation->exact->abandonSourceWrite(permit);throw;}}
template<class T>class FieldCell {R5900Context& ctx_;T* field_;public:FieldCell(R5900Context& c,T* f):ctx_(c),field_(f){}operator T()const{return readField(ctx_,field_);}T operator=(T v){writeField(ctx_,field_,v);return v;}template<class V>T operator|=(V v){return *this=T(T(*this)|v);}template<class V>T operator&=(V v){return *this=T(T(*this)&v);}};
template<class T>FieldCell<T> cell(uint8_t*,R5900Context& c,T* f){return {c,f};}
template<class T>T gpr(R5900Context* c,unsigned r){if(r>=32)throw std::out_of_range("CPU IRQ GPR");return r?readField(*c,reinterpret_cast<const T*>(&c->r[r])):T{};}
template<class T>void put(R5900Context* c,unsigned r,T v){if(r>=32)throw std::out_of_range("CPU IRQ GPR");if(r)writeField(*c,reinterpret_cast<T*>(&c->r[r]),v);}
inline void requireMmioSource(uint32_t address,uint32_t bytes,const void* store=nullptr){
    if(!invocation||!entryScope)throw std::invalid_argument("IRQ MMIO has no original integer source");const auto identity=currentWriteIdentity();identity.validateOnEe();const auto& o=identity.origin;
    if(!site(o.pc,o.word))throw std::invalid_argument("IRQ MMIO lacks exact original instruction");const uint32_t op=o.word>>26u,rs=(o.word>>21u)&31u,rt=(o.word>>16u)&31u;
    const uint32_t expected=store?(op==0x28u?1u:op==0x2bu?4u:op==0x3fu?8u:op==0x1fu?16u:0u):(op==0x24u?1u:op==0x23u?4u:op==0x37u?8u:op==0x1eu?16u:0u);
    const uint32_t operand=gpr<uint32_t>(&invocation->lease->initializer()->context(),rs)+uint32_t(int32_t(int16_t(o.word)));
    if(bytes!=expected||address!=operand)throw std::invalid_argument("IRQ MMIO differs from actual original width/address operands");
    // Actual original DMA/GIF orchestration only; the opaque packet still goes
    // through Runtime DMA and its existing typed upload path.
    const uint32_t physical=address&0x1fffffffu;
    const bool dma=physical>=0x10008000u&&physical<=0x1000a080u&&(((physical-0x10008000u)&0xfffu)==0u||((physical-0x10008000u)&0xfffu)==0x10u||((physical-0x10008000u)&0xfffu)==0x20u||((physical-0x10008000u)&0xfffu)==0x30u||((physical-0x10008000u)&0xfffu)==0x80u);
    const bool system=physical==0x10003c00u||physical==0x10005000u||physical==0x10000000u||physical==0x12001010u||physical==0x12001040u;
    if(!dma&&!system)throw std::invalid_argument("IRQ MMIO reached unreviewed register/window");
    if(store){std::array<uint8_t,16> authored{};if(rt)std::memcpy(authored.data(),&invocation->lease->initializer()->context().r[rt],bytes);if(std::memcmp(authored.data(),store,bytes))throw std::invalid_argument("IRQ MMIO store differs from retained original integer operand");}
}
inline uint32_t mmioLoad32(PS2Runtime& runtime,uint8_t* ram,R5900Context* context,uint32_t address){if(!invocation||&runtime!=&invocation->lease->initializer()->runtime()||context!=&invocation->lease->initializer()->context()||ram!=runtime.memory().getRDRAM())throw std::invalid_argument("Foreign actual IRQ MMIO Runtime");requireMmioSource(address,4u);return runtime.Load32(ram,context,address);}
inline void mmioStore32(PS2Runtime& runtime,uint8_t* ram,R5900Context* context,uint32_t address,uint32_t value){if(!invocation||&runtime!=&invocation->lease->initializer()->runtime()||context!=&invocation->lease->initializer()->context()||ram!=runtime.memory().getRDRAM())throw std::invalid_argument("Foreign actual IRQ MMIO Runtime");requireMmioSource(address,4u,&value);runtime.Store32(ram,context,address,value);}
template<class T>T memoryRead(uint32_t address){auto& rt=invocation->lease->initializer()->runtime();if(PS2Runtime::isSpecialAddress(address)&&!rt.memory().isScratchpad(address)&&rt.memory().translateAddress(address)>=PS2_RAM_SIZE){requireMmioSource(address,sizeof(T));auto* ram=rt.memory().getRDRAM();auto* c=&invocation->lease->initializer()->context();if constexpr(sizeof(T)==1)return T(rt.Load8(ram,c,address));else if constexpr(sizeof(T)==4)return T(rt.Load32(ram,c,address));else if constexpr(sizeof(T)==8)return T(rt.Load64(ram,c,address));else if constexpr(sizeof(T)==16)return rt.Load128(ram,c,address);else throw std::runtime_error("Unreviewed IRQ MMIO width");}
    const bool spr=rt.memory().isScratchpad(address);const uint32_t at=spr?rt.memory().translateAddress(address):(address&PS2_RAM_MASK);T value{};invocation->cpu->readOriginalCpuIrq(invocation->lease,spr?SourceSpace::Spr:SourceSpace::Ram,at,&value,sizeof(T),entryScope->origin());return value;}
template<class T>void memoryWrite(uint32_t address,T value){auto& rt=invocation->lease->initializer()->runtime();auto& c=invocation->lease->initializer()->context();if(PS2Runtime::isSpecialAddress(address)&&!rt.memory().isScratchpad(address)&&rt.memory().translateAddress(address)>=PS2_RAM_SIZE){requireMmioSource(address,sizeof(T),&value);if constexpr(sizeof(T)==1)rt.Store8(rt.memory().getRDRAM(),&c,address,value);else if constexpr(sizeof(T)==4)rt.Store32(rt.memory().getRDRAM(),&c,address,value);else if constexpr(sizeof(T)==8)rt.Store64(rt.memory().getRDRAM(),&c,address,value);else if constexpr(sizeof(T)==16)rt.Store128(rt.memory().getRDRAM(),&c,address,value);return;}
    const bool spr=rt.memory().isScratchpad(address);const auto space=spr?SourceSpace::Spr:SourceSpace::Ram;const uint32_t at=spr?rt.memory().translateAddress(address):(address&PS2_RAM_MASK),pc=c.pc;
    auto permit=invocation->cpu->beginOriginalCpuIrqWrite(invocation->lease,space,at,&value,sizeof(T),entryScope->origin(),false);auto* bank=static_cast<uint8_t*>(const_cast<void*>(spr?invocation->target->sprIdentity():invocation->target->ramIdentity()));
    try{invocation->exact->authorizeSourceWrite(permit,space,at,&value,sizeof(T),&c,pc);std::memcpy(bank+at,permit->data(),sizeof(T));invocation->exact->finishSourceWrite(permit,space,at,&c,pc);}catch(...){invocation->exact->abandonSourceWrite(permit);throw;}}
}
#define REO_SOURCE_READ(C,F) reo_irq_integer::readField(*(C),&(F))
#define REO_SOURCE_WRITE(R,C,F) reo_irq_integer::cell((R),*(C),&(F))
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
#define GPR_U32(C,R) reo_irq_integer::gpr<uint32_t>((C),(R))
#define GPR_S32(C,R) reo_irq_integer::gpr<int32_t>((C),(R))
#define GPR_U64(C,R) reo_irq_integer::gpr<uint64_t>((C),(R))
#define GPR_S64(C,R) reo_irq_integer::gpr<int64_t>((C),(R))
#define GPR_VEC(C,R) reo_irq_integer::gpr<__m128i>((C),(R))
#define SET_GPR_U32(C,R,V) reo_irq_integer::put((C),(R),uint64_t(int64_t(int32_t(V))))
#define SET_GPR_S32(C,R,V) SET_GPR_U32(C,R,V)
#define SET_GPR_U64(C,R,V) reo_irq_integer::put((C),(R),uint64_t(V))
#define SET_GPR_S64(C,R,V) SET_GPR_U64(C,R,V)
#define SET_GPR_VEC(C,R,V) reo_irq_integer::put((C),(R),__m128i(V))
#undef READ8
#undef READ32
#undef READ64
#undef READ128
#undef WRITE8
#undef WRITE32
#undef WRITE64
#undef WRITE128
#define READ8(A) reo_irq_integer::memoryRead<uint8_t>(A)
#define READ32(A) reo_irq_integer::memoryRead<uint32_t>(A)
#define READ64(A) reo_irq_integer::memoryRead<uint64_t>(A)
#define READ128(A) reo_irq_integer::memoryRead<__m128i>(A)
#define WRITE8(A,V) reo_irq_integer::memoryWrite(A,uint8_t(V))
#define WRITE32(A,V) reo_irq_integer::memoryWrite(A,uint32_t(V))
#define WRITE64(A,V) reo_irq_integer::memoryWrite(A,uint64_t(V))
#define WRITE128(A,V) reo_irq_integer::memoryWrite(A,__m128i(V))
