#pragma once
#include "ps2_runtime.h"
#include <array>
namespace reo_irq_integer {
struct Site{uint32_t pc,word,entry;};
#if defined(REO_GAME_FILE2)
// File #2 does not enroll the File #1 original IRQ source catalogue.
inline constexpr std::array<Site,0> sites{};
#else
inline constexpr Site sites[]{
#include "local_source_catalogues/irq_cpu_sites.inc"
};
#endif
inline const Site* site(uint32_t pc,uint32_t word)noexcept{for(const auto& s:sites)if(s.pc==pc&&s.word==word)return &s;return nullptr;}
void ReoCpuIrq_18d160(uint8_t*,R5900Context*,PS2Runtime*);
void ReoCpuIrq_18dca0(uint8_t*,R5900Context*,PS2Runtime*);
void ReoCpuIrq_1a0d70(uint8_t*,R5900Context*,PS2Runtime*);
void ReoCpuIrq_1a1330(uint8_t*,R5900Context*,PS2Runtime*);
void ReoCpuIrq_103390(uint8_t*,R5900Context*,PS2Runtime*);
void ReoCpuIrq_103000(uint8_t*,R5900Context*,PS2Runtime*);
void ReoCpuIrq_102f08(uint8_t*,R5900Context*,PS2Runtime*);
void ReoCpuIrq_1036a0(uint8_t*,R5900Context*,PS2Runtime*);
void ReoCpuIrq_11d660(uint8_t*,R5900Context*,PS2Runtime*);
void ReoCpuIrq_11d6b8(uint8_t*,R5900Context*,PS2Runtime*);
void ReoCpuIrq_1152a0(uint8_t*,R5900Context*,PS2Runtime*);
void ReoCpuIrq_1143c0(uint8_t*,R5900Context*,PS2Runtime*);
}
