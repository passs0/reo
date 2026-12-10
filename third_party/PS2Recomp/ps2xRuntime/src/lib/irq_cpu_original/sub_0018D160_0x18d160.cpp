#include "ps2_runtime_macros.h"
#include "ps2_runtime.h"
#include "ps2_recompiled_functions.h"
#include "ps2_recompiled_stubs.h"

#include "ps2_syscalls.h"
#include "ps2_stubs.h"

#ifdef PS2_FUNCTION_LOG_TRACKER
#include "ps2_log.h"
#endif

#include "irq_cpu_original_access.hpp"
namespace reo_irq_integer {
// Function: sub_0018D160
// Address: 0x18d160 - 0x18d46c
void ReoCpuIrq_18d160(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {
    reo_irq_integer::EntryScope reo_source_entry(runtime,ctx,&ReoCpuIrq_18d160);
    if(reo_irq_integer::dispatchEntry(rdram,*ctx,*runtime,0x18d160u))return;
    reo_source_entry.at(0x18d160u,0x27bdffc0u);

#ifdef PS2_FUNCTION_LOG_TRACKER
    PS_LOG_ENTRY("ReoCpuIrq_18d160");
#endif

    switch (REO_SOURCE_READ(ctx,ctx->pc)) {
        case 0x18d214u: goto label_18d214;
        case 0x18d374u: goto label_18d374;
        case 0x18d3c8u: goto label_18d3c8;
        case 0x18d448u: goto label_18d448;
        default: break;
    }

    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d160u;
    reo_source_entry.at(0x18d160u,0x27bdffc0u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d160u;
    SET_GPR_S32(ctx, 29, (int32_t)ADD32(GPR_U32(ctx, 29), 4294967232));
    reo_source_entry.at(0x18d164u,0x24020001u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d164u;
    SET_GPR_S32(ctx, 2, (int32_t)ADD32(GPR_U32(ctx, 0), 1));
    reo_source_entry.at(0x18d168u,0xffbf0030u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d168u;
    WRITE64(ADD32(GPR_U32(ctx, 29), 48), GPR_U64(ctx, 31));
    reo_source_entry.at(0x18d16cu,0x7fb20020u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d16cu;
    WRITE128(ADD32(GPR_U32(ctx, 29), 32), GPR_VEC(ctx, 18));
    reo_source_entry.at(0x18d170u,0x7fb10010u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d170u;
    WRITE128(ADD32(GPR_U32(ctx, 29), 16), GPR_VEC(ctx, 17));
    reo_source_entry.at(0x18d174u,0x3c12002au);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d174u;
    SET_GPR_S32(ctx, 18, (int32_t)((uint32_t)42 << 16));
    reo_source_entry.at(0x18d178u,0x7fb00000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d178u;
    WRITE128(ADD32(GPR_U32(ctx, 29), 0), GPR_VEC(ctx, 16));
    reo_source_entry.at(0x18d17cu,0x10820003u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D17Cu;
    {
        const bool branch_taken_0x18d17c = (GPR_U64(ctx, 4) == GPR_U64(ctx, 2));
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D180u;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x18D17Cu;
    reo_source_entry.at(0x18d180u,0x2652f6f0u);
        SET_GPR_S32(ctx, 18, (int32_t)ADD32(GPR_U32(ctx, 18), 4294964976));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        if (branch_taken_0x18d17c) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D18Cu;
            goto label_18d18c;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D184u;
    reo_source_entry.at(0x18d184u,0x100000b0u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D184u;
    {
        const bool branch_taken_0x18d184 = (GPR_U64(ctx, 0) == GPR_U64(ctx, 0));
        if (branch_taken_0x18d184) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D448u;
            goto label_18d448;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D18Cu;
label_18d18c:
    reo_source_entry.at(0x18d18cu,0x8e430000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d18cu;
    SET_GPR_S32(ctx, 3, (int32_t)READ32(ADD32(GPR_U32(ctx, 18), 0)));
    reo_source_entry.at(0x18d190u,0x3c020023u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d190u;
    SET_GPR_S32(ctx, 2, (int32_t)((uint32_t)35 << 16));
    reo_source_entry.at(0x18d194u,0x2442fdf0u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d194u;
    SET_GPR_S32(ctx, 2, (int32_t)ADD32(GPR_U32(ctx, 2), 4294966768));
    // 0x18d198: 0x31880  sll         $v1, $v1, 2
    reo_source_entry.at(0x18d198u,0x00031880u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d198u;
    SET_GPR_S32(ctx, 3, (int32_t)SLL32(GPR_U32(ctx, 3), 2));
    // 0x18d19c: 0x431021  addu        $v0, $v0, $v1
    reo_source_entry.at(0x18d19cu,0x00431021u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d19cu;
    SET_GPR_S32(ctx, 2, (int32_t)ADD32(GPR_U32(ctx, 2), GPR_U32(ctx, 3)));
    reo_source_entry.at(0x18d1a0u,0x8c420000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d1a0u;
    SET_GPR_S32(ctx, 2, (int32_t)READ32(ADD32(GPR_U32(ctx, 2), 0)));
    reo_source_entry.at(0x18d1a4u,0x8c440000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d1a4u;
    SET_GPR_S32(ctx, 4, (int32_t)READ32(ADD32(GPR_U32(ctx, 2), 0)));
    reo_source_entry.at(0x18d1a8u,0x30820100u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d1a8u;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 4) & (uint64_t)(uint16_t)256);
    reo_source_entry.at(0x18d1acu,0x144000a6u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D1ACu;
    {
        const bool branch_taken_0x18d1ac = (GPR_U64(ctx, 2) != GPR_U64(ctx, 0));
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D1B0u;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x18D1ACu;
    reo_source_entry.at(0x18d1b0u,0x3083000cu);
        SET_GPR_U64(ctx, 3, GPR_U64(ctx, 4) & (uint64_t)(uint16_t)12);
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        if (branch_taken_0x18d1ac) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D448u;
            goto label_18d448;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D1B4u;
    reo_source_entry.at(0x18d1b4u,0x24020004u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d1b4u;
    SET_GPR_S32(ctx, 2, (int32_t)ADD32(GPR_U32(ctx, 0), 4));
    reo_source_entry.at(0x18d1b8u,0x14620009u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D1B8u;
    {
        const bool branch_taken_0x18d1b8 = (GPR_U64(ctx, 3) != GPR_U64(ctx, 2));
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D1BCu;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x18D1B8u;
    reo_source_entry.at(0x18d1bcu,0x30820080u);
        SET_GPR_U64(ctx, 2, GPR_U64(ctx, 4) & (uint64_t)(uint16_t)128);
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        if (branch_taken_0x18d1b8) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D1E0u;
            goto label_18d1e0;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D1C0u;
    reo_source_entry.at(0x18d1c0u,0x104000a1u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D1C0u;
    {
        const bool branch_taken_0x18d1c0 = (GPR_U64(ctx, 2) == GPR_U64(ctx, 0));
        if (branch_taken_0x18d1c0) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D448u;
            goto label_18d448;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D1C8u;
    reo_source_entry.at(0x18d1c8u,0x3c028000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d1c8u;
    SET_GPR_S32(ctx, 2, (int32_t)((uint32_t)32768 << 16));
    // 0x18d1cc: 0x821024  and         $v0, $a0, $v0
    reo_source_entry.at(0x18d1ccu,0x00821024u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d1ccu;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 4) & GPR_U64(ctx, 2));
    reo_source_entry.at(0x18d1d0u,0x14400009u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D1D0u;
    {
        const bool branch_taken_0x18d1d0 = (GPR_U64(ctx, 2) != GPR_U64(ctx, 0));
        if (branch_taken_0x18d1d0) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D1F8u;
            goto label_18d1f8;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D1D8u;
    reo_source_entry.at(0x18d1d8u,0x1000009bu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D1D8u;
    {
        const bool branch_taken_0x18d1d8 = (GPR_U64(ctx, 0) == GPR_U64(ctx, 0));
        if (branch_taken_0x18d1d8) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D448u;
            goto label_18d448;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D1E0u;
label_18d1e0:
    reo_source_entry.at(0x18d1e0u,0x14600099u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D1E0u;
    {
        const bool branch_taken_0x18d1e0 = (GPR_U64(ctx, 3) != GPR_U64(ctx, 0));
        if (branch_taken_0x18d1e0) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D448u;
            goto label_18d448;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D1E8u;
    reo_source_entry.at(0x18d1e8u,0x8e420030u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d1e8u;
    SET_GPR_S32(ctx, 2, (int32_t)READ32(ADD32(GPR_U32(ctx, 18), 48)));
    reo_source_entry.at(0x18d1ecu,0x30420001u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d1ecu;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 2) & (uint64_t)(uint16_t)1);
    reo_source_entry.at(0x18d1f0u,0x10400095u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D1F0u;
    {
        const bool branch_taken_0x18d1f0 = (GPR_U64(ctx, 2) == GPR_U64(ctx, 0));
        if (branch_taken_0x18d1f0) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D448u;
            goto label_18d448;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D1F8u;
label_18d1f8:
    reo_source_entry.at(0x18d1f8u,0x3c01002au);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d1f8u;
    SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)42 << 16));
    reo_source_entry.at(0x18d1fcu,0x8c22fdb4u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d1fcu;
    SET_GPR_S32(ctx, 2, (int32_t)READ32(ADD32(GPR_U32(ctx, 1), 4294966708)));
    reo_source_entry.at(0x18d200u,0x38500001u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d200u;
    SET_GPR_U64(ctx, 16, GPR_U64(ctx, 2) ^ (uint64_t)(uint16_t)1);
    // 0x18d204: 0x101080  sll         $v0, $s0, 2
    reo_source_entry.at(0x18d204u,0x00101080u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d204u;
    SET_GPR_S32(ctx, 2, (int32_t)SLL32(GPR_U32(ctx, 16), 2));
    // 0x18d208: 0x521021  addu        $v0, $v0, $s2
    reo_source_entry.at(0x18d208u,0x00521021u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d208u;
    SET_GPR_S32(ctx, 2, (int32_t)ADD32(GPR_U32(ctx, 2), GPR_U32(ctx, 18)));
    reo_source_entry.at(0x18d20cu,0x0c063728u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D20Cu;
    SET_GPR_U32(ctx, 31, 0x18D214u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D210u;
    REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x18D20Cu;
    reo_source_entry.at(0x18d210u,0x8c44000cu);
        SET_GPR_S32(ctx, 4, (int32_t)READ32(ADD32(GPR_U32(ctx, 2), 12)));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18DCA0u;
    if (reo_irq_integer::hasFunction(*runtime,0x18DCA0u)) {
        auto targetFn = reo_irq_integer::lookupFunction(*runtime,0x18DCA0u);
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        targetFn(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D214u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x18D214u) { return; }
    } else {
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        ReoCpuIrq_18dca0(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D214u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x18D214u) { return; }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D214u;
label_18d214:
    // 0x18d214: 0x101880  sll         $v1, $s0, 2
    reo_source_entry.at(0x18d214u,0x00101880u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d214u;
    SET_GPR_S32(ctx, 3, (int32_t)SLL32(GPR_U32(ctx, 16), 2));
    // 0x18d218: 0x722821  addu        $a1, $v1, $s2
    reo_source_entry.at(0x18d218u,0x00722821u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d218u;
    SET_GPR_S32(ctx, 5, (int32_t)ADD32(GPR_U32(ctx, 3), GPR_U32(ctx, 18)));
    reo_source_entry.at(0x18d21cu,0x8ca30014u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d21cu;
    SET_GPR_S32(ctx, 3, (int32_t)READ32(ADD32(GPR_U32(ctx, 5), 20)));
    reo_source_entry.at(0x18d220u,0x2463ffffu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d220u;
    SET_GPR_S32(ctx, 3, (int32_t)ADD32(GPR_U32(ctx, 3), 4294967295));
    reo_source_entry.at(0x18d224u,0xaca30014u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d224u;
    WRITE32(ADD32(GPR_U32(ctx, 5), 20), GPR_U32(ctx, 3));
    reo_source_entry.at(0x18d228u,0x8ca30024u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d228u;
    SET_GPR_S32(ctx, 3, (int32_t)READ32(ADD32(GPR_U32(ctx, 5), 36)));
    reo_source_entry.at(0x18d22cu,0x24640001u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d22cu;
    SET_GPR_S32(ctx, 4, (int32_t)ADD32(GPR_U32(ctx, 3), 1));
    // 0x18d230: 0x31880  sll         $v1, $v1, 2
    reo_source_entry.at(0x18d230u,0x00031880u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d230u;
    SET_GPR_S32(ctx, 3, (int32_t)SLL32(GPR_U32(ctx, 3), 2));
    reo_source_entry.at(0x18d234u,0xaca40024u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d234u;
    WRITE32(ADD32(GPR_U32(ctx, 5), 36), GPR_U32(ctx, 4));
    // 0x18d238: 0x431821  addu        $v1, $v0, $v1
    reo_source_entry.at(0x18d238u,0x00431821u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d238u;
    SET_GPR_S32(ctx, 3, (int32_t)ADD32(GPR_U32(ctx, 2), GPR_U32(ctx, 3)));
    reo_source_entry.at(0x18d23cu,0x8ca40024u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d23cu;
    SET_GPR_S32(ctx, 4, (int32_t)READ32(ADD32(GPR_U32(ctx, 5), 36)));
    reo_source_entry.at(0x18d240u,0x8c710000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d240u;
    SET_GPR_S32(ctx, 17, (int32_t)READ32(ADD32(GPR_U32(ctx, 3), 0)));
    reo_source_entry.at(0x18d244u,0x8e430004u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d244u;
    SET_GPR_S32(ctx, 3, (int32_t)READ32(ADD32(GPR_U32(ctx, 18), 4)));
    reo_source_entry.at(0x18d248u,0x14830002u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D248u;
    {
        const bool branch_taken_0x18d248 = (GPR_U64(ctx, 4) != GPR_U64(ctx, 3));
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D24Cu;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x18D248u;
    reo_source_entry.at(0x18d24cu,0x3c04f000u);
        SET_GPR_S32(ctx, 4, (int32_t)((uint32_t)61440 << 16));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        if (branch_taken_0x18d248) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D254u;
            goto label_18d254;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D250u;
    reo_source_entry.at(0x18d250u,0xaca00024u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d250u;
    WRITE32(ADD32(GPR_U32(ctx, 5), 36), GPR_U32(ctx, 0));
label_18d254:
    reo_source_entry.at(0x18d254u,0x24030002u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d254u;
    SET_GPR_S32(ctx, 3, (int32_t)ADD32(GPR_U32(ctx, 0), 2));
    reo_source_entry.at(0x18d258u,0x02242024u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d258u;
    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 17) & GPR_U64(ctx, 4));
    // 0x18d25c: 0x42702  srl         $a0, $a0, 28
    reo_source_entry.at(0x18d25cu,0x00042702u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d25cu;
    SET_GPR_S32(ctx, 4, (int32_t)SRL32(GPR_U32(ctx, 4), 28));
    reo_source_entry.at(0x18d260u,0x10830003u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D260u;
    {
        const bool branch_taken_0x18d260 = (GPR_U64(ctx, 4) == GPR_U64(ctx, 3));
        if (branch_taken_0x18d260) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D270u;
            goto label_18d270;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D268u;
    reo_source_entry.at(0x18d268u,0x1000000fu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D268u;
    {
        const bool branch_taken_0x18d268 = (GPR_U64(ctx, 0) == GPR_U64(ctx, 0));
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D26Cu;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x18D268u;
            // 0x18d26c: 0x101880  sll         $v1, $s0, 2 (Delay Slot)
    reo_source_entry.at(0x18d26cu,0x00101880u);
        SET_GPR_S32(ctx, 3, (int32_t)SLL32(GPR_U32(ctx, 16), 2));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        if (branch_taken_0x18d268) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D2A8u;
            goto label_18d2a8;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D270u;
label_18d270:
    reo_source_entry.at(0x18d270u,0xae400030u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d270u;
    WRITE32(ADD32(GPR_U32(ctx, 18), 48), GPR_U32(ctx, 0));
    reo_source_entry.at(0x18d274u,0x3c011000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d274u;
    SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)4096 << 16));
    reo_source_entry.at(0x18d278u,0xac203c00u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d278u;
    reo_irq_integer::mmioStore32(*runtime,rdram, ctx, ADD32(GPR_U32(ctx, 1), 15360), GPR_U32(ctx, 0)); // MMIO: 0x10003c00
    reo_source_entry.at(0x18d27cu,0x3c011200u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d27cu;
    SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)4608 << 16));
    reo_source_entry.at(0x18d280u,0xfc201040u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d280u;
    WRITE64(ADD32(GPR_U32(ctx, 1), 4160), GPR_U64(ctx, 0));
    reo_source_entry.at(0x18d284u,0x3c010029u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d284u;
    SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)41 << 16));
    reo_source_entry.at(0x18d288u,0xdc234158u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d288u;
    SET_GPR_U64(ctx, 3, READ64(ADD32(GPR_U32(ctx, 1), 16728)));
    reo_source_entry.at(0x18d28cu,0x3c011200u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d28cu;
    SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)4608 << 16));
    reo_source_entry.at(0x18d290u,0xfc231010u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d290u;
    WRITE64(ADD32(GPR_U32(ctx, 1), 4112), GPR_U64(ctx, 3));
    reo_source_entry.at(0x18d294u,0x3c010023u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d294u;
    SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)35 << 16));
    reo_source_entry.at(0x18d298u,0x7823fde0u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d298u;
    SET_GPR_VEC(ctx, 3, READ128(ADD32(GPR_U32(ctx, 1), 4294966752)));
    reo_source_entry.at(0x18d29cu,0x3c011000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d29cu;
    SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)4096 << 16));
    reo_source_entry.at(0x18d2a0u,0x7c235000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d2a0u;
    WRITE128(ADD32(GPR_U32(ctx, 1), 20480), GPR_VEC(ctx, 3));
    // 0x18d2a4: 0x101880  sll         $v1, $s0, 2
    reo_source_entry.at(0x18d2a4u,0x00101880u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d2a4u;
    SET_GPR_S32(ctx, 3, (int32_t)SLL32(GPR_U32(ctx, 16), 2));
label_18d2a8:
    // 0x18d2a8: 0x721821  addu        $v1, $v1, $s2
    reo_source_entry.at(0x18d2a8u,0x00721821u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d2a8u;
    SET_GPR_S32(ctx, 3, (int32_t)ADD32(GPR_U32(ctx, 3), GPR_U32(ctx, 18)));
    reo_source_entry.at(0x18d2acu,0x8c64001cu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d2acu;
    SET_GPR_S32(ctx, 4, (int32_t)READ32(ADD32(GPR_U32(ctx, 3), 28)));
    reo_source_entry.at(0x18d2b0u,0x8c630024u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d2b0u;
    SET_GPR_S32(ctx, 3, (int32_t)READ32(ADD32(GPR_U32(ctx, 3), 36)));
    reo_source_entry.at(0x18d2b4u,0x10830064u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D2B4u;
    {
        const bool branch_taken_0x18d2b4 = (GPR_U64(ctx, 4) == GPR_U64(ctx, 3));
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D2B8u;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x18D2B4u;
            // 0x18d2b8: 0x32080  sll         $a0, $v1, 2 (Delay Slot)
    reo_source_entry.at(0x18d2b8u,0x00032080u);
        SET_GPR_S32(ctx, 4, (int32_t)SLL32(GPR_U32(ctx, 3), 2));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        if (branch_taken_0x18d2b4) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D448u;
            goto label_18d448;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D2BCu;
    // 0x18d2bc: 0x441021  addu        $v0, $v0, $a0
    reo_source_entry.at(0x18d2bcu,0x00441021u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d2bcu;
    SET_GPR_S32(ctx, 2, (int32_t)ADD32(GPR_U32(ctx, 2), GPR_U32(ctx, 4)));
    reo_source_entry.at(0x18d2c0u,0x3c03f000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d2c0u;
    SET_GPR_S32(ctx, 3, (int32_t)((uint32_t)61440 << 16));
    reo_source_entry.at(0x18d2c4u,0x8c510000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d2c4u;
    SET_GPR_S32(ctx, 17, (int32_t)READ32(ADD32(GPR_U32(ctx, 2), 0)));
    reo_source_entry.at(0x18d2c8u,0x02231024u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d2c8u;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 17) & GPR_U64(ctx, 3));
    reo_source_entry.at(0x18d2ccu,0xae51002cu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d2ccu;
    WRITE32(ADD32(GPR_U32(ctx, 18), 44), GPR_U32(ctx, 17));
    // 0x18d2d0: 0x11893c  dsll32      $s1, $s1, 4
    reo_source_entry.at(0x18d2d0u,0x0011893cu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d2d0u;
    SET_GPR_U64(ctx, 17, GPR_U64(ctx, 17) << (32 + 4));
    // 0x18d2d4: 0x11893e  dsrl32      $s1, $s1, 4
    reo_source_entry.at(0x18d2d4u,0x0011893eu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d2d4u;
    SET_GPR_U64(ctx, 17, GPR_U64(ctx, 17) >> (32 + 4));
    reo_source_entry.at(0x18d2d8u,0x1220005bu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D2D8u;
    {
        const bool branch_taken_0x18d2d8 = (GPR_U64(ctx, 17) == GPR_U64(ctx, 0));
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D2DCu;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x18D2D8u;
            // 0x18d2dc: 0x22702  srl         $a0, $v0, 28 (Delay Slot)
    reo_source_entry.at(0x18d2dcu,0x00022702u);
        SET_GPR_S32(ctx, 4, (int32_t)SRL32(GPR_U32(ctx, 2), 28));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        if (branch_taken_0x18d2d8) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D448u;
            goto label_18d448;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D2E0u;
    reo_source_entry.at(0x18d2e0u,0x2c810006u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d2e0u;
    SET_GPR_U64(ctx, 1, ((uint64_t)GPR_U64(ctx, 4) < (uint64_t)(int64_t)(int32_t)6) ? 1 : 0);
    reo_source_entry.at(0x18d2e4u,0x10200058u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D2E4u;
    {
        const bool branch_taken_0x18d2e4 = (GPR_U64(ctx, 1) == GPR_U64(ctx, 0));
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D2E8u;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x18D2E4u;
    reo_source_entry.at(0x18d2e8u,0x3c030024u);
        SET_GPR_S32(ctx, 3, (int32_t)((uint32_t)36 << 16));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        if (branch_taken_0x18d2e4) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D448u;
            goto label_18d448;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D2ECu;
    // 0x18d2ec: 0x41080  sll         $v0, $a0, 2
    reo_source_entry.at(0x18d2ecu,0x00041080u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d2ecu;
    SET_GPR_S32(ctx, 2, (int32_t)SLL32(GPR_U32(ctx, 4), 2));
    reo_source_entry.at(0x18d2f0u,0x24631c10u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d2f0u;
    SET_GPR_S32(ctx, 3, (int32_t)ADD32(GPR_U32(ctx, 3), 7184));
    // 0x18d2f4: 0x431021  addu        $v0, $v0, $v1
    reo_source_entry.at(0x18d2f4u,0x00431021u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d2f4u;
    SET_GPR_S32(ctx, 2, (int32_t)ADD32(GPR_U32(ctx, 2), GPR_U32(ctx, 3)));
    reo_source_entry.at(0x18d2f8u,0x8c420000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d2f8u;
    SET_GPR_S32(ctx, 2, (int32_t)READ32(ADD32(GPR_U32(ctx, 2), 0)));
    // 0x18d2fc: 0x400008  jr          $v0
    reo_source_entry.at(0x18d2fcu,0x00400008u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D2FCu;
    {
        uint32_t jumpTarget = GPR_U32(ctx, 2);
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = jumpTarget;
        switch (jumpTarget) {
            case 0x18D304u: goto label_18d304;
            case 0x18D37Cu: goto label_18d37c;
            default: break;
        }
        return;
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D304u;
label_18d304:
    reo_source_entry.at(0x18d304u,0x8e470000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d304u;
    SET_GPR_S32(ctx, 7, (int32_t)READ32(ADD32(GPR_U32(ctx, 18), 0)));
    reo_source_entry.at(0x18d308u,0x3c09002au);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d308u;
    SET_GPR_S32(ctx, 9, (int32_t)((uint32_t)42 << 16));
    reo_source_entry.at(0x18d30cu,0x2529fd74u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d30cu;
    SET_GPR_S32(ctx, 9, (int32_t)ADD32(GPR_U32(ctx, 9), 4294966644));
    reo_source_entry.at(0x18d310u,0x2404ffbfu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d310u;
    SET_GPR_S32(ctx, 4, (int32_t)ADD32(GPR_U32(ctx, 0), 4294967231));
    reo_source_entry.at(0x18d314u,0x64060040u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d314u;
    SET_GPR_S64(ctx, 6, (int64_t)GPR_S64(ctx, 0) + (int64_t)(int32_t)64);
    reo_source_entry.at(0x18d318u,0x2402ff7fu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d318u;
    SET_GPR_S32(ctx, 2, (int32_t)ADD32(GPR_U32(ctx, 0), 4294967167));
    reo_source_entry.at(0x18d31cu,0x64030080u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d31cu;
    SET_GPR_S64(ctx, 3, (int64_t)GPR_S64(ctx, 0) + (int64_t)(int32_t)128);
    // 0x18d320: 0x73880  sll         $a3, $a3, 2
    reo_source_entry.at(0x18d320u,0x00073880u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d320u;
    SET_GPR_S32(ctx, 7, (int32_t)SLL32(GPR_U32(ctx, 7), 2));
    reo_source_entry.at(0x18d324u,0x01273821u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d324u;
    SET_GPR_S32(ctx, 7, (int32_t)ADD32(GPR_U32(ctx, 9), GPR_U32(ctx, 7)));
    reo_source_entry.at(0x18d328u,0x8ce80000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d328u;
    SET_GPR_S32(ctx, 8, (int32_t)READ32(ADD32(GPR_U32(ctx, 7), 0)));
    reo_source_entry.at(0x18d32cu,0x91070000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d32cu;
    SET_GPR_U32(ctx, 7, (uint8_t)READ8(ADD32(GPR_U32(ctx, 8), 0)));
    // 0x18d330: 0xe42024  and         $a0, $a3, $a0
    reo_source_entry.at(0x18d330u,0x00e42024u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d330u;
    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 7) & GPR_U64(ctx, 4));
    // 0x18d334: 0x862025  or          $a0, $a0, $a2
    reo_source_entry.at(0x18d334u,0x00862025u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d334u;
    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 4) | GPR_U64(ctx, 6));
    reo_source_entry.at(0x18d338u,0xa1040000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d338u;
    WRITE8(ADD32(GPR_U32(ctx, 8), 0), (uint8_t)GPR_U32(ctx, 4));
    reo_source_entry.at(0x18d33cu,0x8e440000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d33cu;
    SET_GPR_S32(ctx, 4, (int32_t)READ32(ADD32(GPR_U32(ctx, 18), 0)));
    // 0x18d340: 0x42080  sll         $a0, $a0, 2
    reo_source_entry.at(0x18d340u,0x00042080u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d340u;
    SET_GPR_S32(ctx, 4, (int32_t)SLL32(GPR_U32(ctx, 4), 2));
    reo_source_entry.at(0x18d344u,0x01242021u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d344u;
    SET_GPR_S32(ctx, 4, (int32_t)ADD32(GPR_U32(ctx, 9), GPR_U32(ctx, 4)));
    reo_source_entry.at(0x18d348u,0x8c860000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d348u;
    SET_GPR_S32(ctx, 6, (int32_t)READ32(ADD32(GPR_U32(ctx, 4), 0)));
    reo_source_entry.at(0x18d34cu,0x90c40000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d34cu;
    SET_GPR_U32(ctx, 4, (uint8_t)READ8(ADD32(GPR_U32(ctx, 6), 0)));
    // 0x18d350: 0x821024  and         $v0, $a0, $v0
    reo_source_entry.at(0x18d350u,0x00821024u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d350u;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 4) & GPR_U64(ctx, 2));
    // 0x18d354: 0x431025  or          $v0, $v0, $v1
    reo_source_entry.at(0x18d354u,0x00431025u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d354u;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 2) | GPR_U64(ctx, 3));
    reo_source_entry.at(0x18d358u,0xa0c20000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d358u;
    WRITE8(ADD32(GPR_U32(ctx, 6), 0), (uint8_t)GPR_U32(ctx, 2));
    reo_source_entry.at(0x18d35cu,0x8e420000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d35cu;
    SET_GPR_S32(ctx, 2, (int32_t)READ32(ADD32(GPR_U32(ctx, 18), 0)));
    // 0x18d360: 0x21080  sll         $v0, $v0, 2
    reo_source_entry.at(0x18d360u,0x00021080u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d360u;
    SET_GPR_S32(ctx, 2, (int32_t)SLL32(GPR_U32(ctx, 2), 2));
    reo_source_entry.at(0x18d364u,0x01221021u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d364u;
    SET_GPR_S32(ctx, 2, (int32_t)ADD32(GPR_U32(ctx, 9), GPR_U32(ctx, 2)));
    reo_source_entry.at(0x18d368u,0x8c440000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d368u;
    SET_GPR_S32(ctx, 4, (int32_t)READ32(ADD32(GPR_U32(ctx, 2), 0)));
    reo_source_entry.at(0x18d36cu,0x0c040ce4u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D36Cu;
    SET_GPR_U32(ctx, 31, 0x18D374u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D370u;
    REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x18D36Cu;
    reo_source_entry.at(0x18d370u,0x0220282du);
        SET_GPR_U64(ctx, 5, (uint64_t)GPR_U64(ctx, 17) + (uint64_t)GPR_U64(ctx, 0));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103390u;
    if (reo_irq_integer::hasFunction(*runtime,0x103390u)) {
        auto targetFn = reo_irq_integer::lookupFunction(*runtime,0x103390u);
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        targetFn(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D374u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x18D374u) { return; }
    } else {
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        ReoCpuIrq_103390(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D374u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x18D374u) { return; }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D374u;
label_18d374:
    reo_source_entry.at(0x18d374u,0x10000034u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D374u;
    {
        const bool branch_taken_0x18d374 = (GPR_U64(ctx, 0) == GPR_U64(ctx, 0));
        if (branch_taken_0x18d374) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D448u;
            goto label_18d448;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D37Cu;
label_18d37c:
    reo_source_entry.at(0x18d37cu,0x8e250080u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d37cu;
    SET_GPR_S32(ctx, 5, (int32_t)READ32(ADD32(GPR_U32(ctx, 17), 128)));
    reo_source_entry.at(0x18d380u,0x3c010029u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d380u;
    SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)41 << 16));
    reo_source_entry.at(0x18d384u,0x2402fdffu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d384u;
    SET_GPR_S32(ctx, 2, (int32_t)ADD32(GPR_U32(ctx, 0), 4294966783));
    reo_source_entry.at(0x18d388u,0x24030002u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d388u;
    SET_GPR_S32(ctx, 3, (int32_t)ADD32(GPR_U32(ctx, 0), 2));
    reo_source_entry.at(0x18d38cu,0x70021389u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d38cu;
    SET_GPR_VEC(ctx, 2, PS2_PCPYLD(GPR_VEC(ctx, 0), GPR_VEC(ctx, 2)));
    // 0x18d390: 0x202d  daddu       $a0, $zero, $zero
    reo_source_entry.at(0x18d390u,0x0000202du);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d390u;
    SET_GPR_U64(ctx, 4, (uint64_t)GPR_U64(ctx, 0) + (uint64_t)GPR_U64(ctx, 0));
    reo_source_entry.at(0x18d394u,0xac254148u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d394u;
    WRITE32(ADD32(GPR_U32(ctx, 1), 16712), GPR_U32(ctx, 5));
    reo_source_entry.at(0x18d398u,0x8e250084u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d398u;
    SET_GPR_S32(ctx, 5, (int32_t)READ32(ADD32(GPR_U32(ctx, 17), 132)));
    reo_source_entry.at(0x18d39cu,0x3c010029u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d39cu;
    SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)41 << 16));
    reo_source_entry.at(0x18d3a0u,0xac254150u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3a0u;
    WRITE32(ADD32(GPR_U32(ctx, 1), 16720), GPR_U32(ctx, 5));
    reo_source_entry.at(0x18d3a4u,0x3c011200u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3a4u;
    SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)4608 << 16));
    reo_source_entry.at(0x18d3a8u,0xfc231000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3a8u;
    WRITE64(ADD32(GPR_U32(ctx, 1), 4096), GPR_U64(ctx, 3));
    reo_source_entry.at(0x18d3acu,0x3c011200u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3acu;
    SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)4608 << 16));
    reo_source_entry.at(0x18d3b0u,0xdc231010u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3b0u;
    SET_GPR_U64(ctx, 3, READ64(ADD32(GPR_U32(ctx, 1), 4112)));
    reo_source_entry.at(0x18d3b4u,0x3c010029u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3b4u;
    SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)41 << 16));
    reo_source_entry.at(0x18d3b8u,0xfc234158u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3b8u;
    WRITE64(ADD32(GPR_U32(ctx, 1), 16728), GPR_U64(ctx, 3));
    reo_source_entry.at(0x18d3bcu,0x3c011200u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3bcu;
    SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)4608 << 16));
    reo_source_entry.at(0x18d3c0u,0x0c0454a8u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D3C0u;
    SET_GPR_U32(ctx, 31, 0x18D3C8u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D3C4u;
    REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x18D3C0u;
    reo_source_entry.at(0x18d3c4u,0xfc221010u);
        WRITE64(ADD32(GPR_U32(ctx, 1), 4112), GPR_U64(ctx, 2));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1152A0u;
    if (reo_irq_integer::hasFunction(*runtime,0x1152A0u)) {
        auto targetFn = reo_irq_integer::lookupFunction(*runtime,0x1152A0u);
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        targetFn(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D3C8u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x18D3C8u) { return; }
    } else {
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        ReoCpuIrq_1152a0(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D3C8u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x18D3C8u) { return; }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D3C8u;
label_18d3c8:
    reo_source_entry.at(0x18d3c8u,0x8e470030u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3c8u;
    SET_GPR_S32(ctx, 7, (int32_t)READ32(ADD32(GPR_U32(ctx, 18), 48)));
    reo_source_entry.at(0x18d3ccu,0x30020001u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3ccu;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 0) & (uint64_t)(uint16_t)1);
    reo_source_entry.at(0x18d3d0u,0x3c09002au);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3d0u;
    SET_GPR_S32(ctx, 9, (int32_t)((uint32_t)42 << 16));
    reo_source_entry.at(0x18d3d4u,0x2404ffbfu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3d4u;
    SET_GPR_S32(ctx, 4, (int32_t)ADD32(GPR_U32(ctx, 0), 4294967231));
    reo_source_entry.at(0x18d3d8u,0x2529fd74u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3d8u;
    SET_GPR_S32(ctx, 9, (int32_t)ADD32(GPR_U32(ctx, 9), 4294966644));
    // 0x18d3dc: 0x23180  sll         $a2, $v0, 6
    reo_source_entry.at(0x18d3dcu,0x00023180u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3dcu;
    SET_GPR_S32(ctx, 6, (int32_t)SLL32(GPR_U32(ctx, 2), 6));
    // 0x18d3e0: 0x219c0  sll         $v1, $v0, 7
    reo_source_entry.at(0x18d3e0u,0x000219c0u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3e0u;
    SET_GPR_S32(ctx, 3, (int32_t)SLL32(GPR_U32(ctx, 2), 7));
    reo_source_entry.at(0x18d3e4u,0x2402ff7fu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3e4u;
    SET_GPR_S32(ctx, 2, (int32_t)ADD32(GPR_U32(ctx, 0), 4294967167));
    reo_source_entry.at(0x18d3e8u,0x34e70001u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3e8u;
    SET_GPR_U64(ctx, 7, GPR_U64(ctx, 7) | (uint64_t)(uint16_t)1);
    reo_source_entry.at(0x18d3ecu,0xae470030u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3ecu;
    WRITE32(ADD32(GPR_U32(ctx, 18), 48), GPR_U32(ctx, 7));
    reo_source_entry.at(0x18d3f0u,0x8e470000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3f0u;
    SET_GPR_S32(ctx, 7, (int32_t)READ32(ADD32(GPR_U32(ctx, 18), 0)));
    // 0x18d3f4: 0x73880  sll         $a3, $a3, 2
    reo_source_entry.at(0x18d3f4u,0x00073880u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3f4u;
    SET_GPR_S32(ctx, 7, (int32_t)SLL32(GPR_U32(ctx, 7), 2));
    reo_source_entry.at(0x18d3f8u,0x01273821u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3f8u;
    SET_GPR_S32(ctx, 7, (int32_t)ADD32(GPR_U32(ctx, 9), GPR_U32(ctx, 7)));
    reo_source_entry.at(0x18d3fcu,0x8ce80000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d3fcu;
    SET_GPR_S32(ctx, 8, (int32_t)READ32(ADD32(GPR_U32(ctx, 7), 0)));
    reo_source_entry.at(0x18d400u,0x91070000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d400u;
    SET_GPR_U32(ctx, 7, (uint8_t)READ8(ADD32(GPR_U32(ctx, 8), 0)));
    // 0x18d404: 0xe42024  and         $a0, $a3, $a0
    reo_source_entry.at(0x18d404u,0x00e42024u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d404u;
    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 7) & GPR_U64(ctx, 4));
    // 0x18d408: 0x862025  or          $a0, $a0, $a2
    reo_source_entry.at(0x18d408u,0x00862025u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d408u;
    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 4) | GPR_U64(ctx, 6));
    reo_source_entry.at(0x18d40cu,0xa1040000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d40cu;
    WRITE8(ADD32(GPR_U32(ctx, 8), 0), (uint8_t)GPR_U32(ctx, 4));
    reo_source_entry.at(0x18d410u,0x8e440000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d410u;
    SET_GPR_S32(ctx, 4, (int32_t)READ32(ADD32(GPR_U32(ctx, 18), 0)));
    // 0x18d414: 0x42080  sll         $a0, $a0, 2
    reo_source_entry.at(0x18d414u,0x00042080u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d414u;
    SET_GPR_S32(ctx, 4, (int32_t)SLL32(GPR_U32(ctx, 4), 2));
    reo_source_entry.at(0x18d418u,0x01242021u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d418u;
    SET_GPR_S32(ctx, 4, (int32_t)ADD32(GPR_U32(ctx, 9), GPR_U32(ctx, 4)));
    reo_source_entry.at(0x18d41cu,0x8c860000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d41cu;
    SET_GPR_S32(ctx, 6, (int32_t)READ32(ADD32(GPR_U32(ctx, 4), 0)));
    reo_source_entry.at(0x18d420u,0x90c40000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d420u;
    SET_GPR_U32(ctx, 4, (uint8_t)READ8(ADD32(GPR_U32(ctx, 6), 0)));
    // 0x18d424: 0x821024  and         $v0, $a0, $v0
    reo_source_entry.at(0x18d424u,0x00821024u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d424u;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 4) & GPR_U64(ctx, 2));
    // 0x18d428: 0x431025  or          $v0, $v0, $v1
    reo_source_entry.at(0x18d428u,0x00431025u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d428u;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 2) | GPR_U64(ctx, 3));
    reo_source_entry.at(0x18d42cu,0xa0c20000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d42cu;
    WRITE8(ADD32(GPR_U32(ctx, 6), 0), (uint8_t)GPR_U32(ctx, 2));
    reo_source_entry.at(0x18d430u,0x8e420000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d430u;
    SET_GPR_S32(ctx, 2, (int32_t)READ32(ADD32(GPR_U32(ctx, 18), 0)));
    // 0x18d434: 0x21080  sll         $v0, $v0, 2
    reo_source_entry.at(0x18d434u,0x00021080u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d434u;
    SET_GPR_S32(ctx, 2, (int32_t)SLL32(GPR_U32(ctx, 2), 2));
    reo_source_entry.at(0x18d438u,0x01221021u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d438u;
    SET_GPR_S32(ctx, 2, (int32_t)ADD32(GPR_U32(ctx, 9), GPR_U32(ctx, 2)));
    reo_source_entry.at(0x18d43cu,0x8c440000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d43cu;
    SET_GPR_S32(ctx, 4, (int32_t)READ32(ADD32(GPR_U32(ctx, 2), 0)));
    reo_source_entry.at(0x18d440u,0x0c040ce4u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D440u;
    SET_GPR_U32(ctx, 31, 0x18D448u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D444u;
    REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x18D440u;
    reo_source_entry.at(0x18d444u,0x0220282du);
        SET_GPR_U64(ctx, 5, (uint64_t)GPR_U64(ctx, 17) + (uint64_t)GPR_U64(ctx, 0));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103390u;
    if (reo_irq_integer::hasFunction(*runtime,0x103390u)) {
        auto targetFn = reo_irq_integer::lookupFunction(*runtime,0x103390u);
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        targetFn(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D448u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x18D448u) { return; }
    } else {
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        ReoCpuIrq_103390(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D448u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x18D448u) { return; }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D448u;
label_18d448:
    // 0x18d448: 0xf  sync
    reo_source_entry.at(0x18d448u,0x0000000fu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d448u;
    // SYNC instruction - memory barrier
// In recompiled code, we don't need explicit memory barriers
    reo_source_entry.at(0x18d44cu,0x42000038u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d44cu;
    REO_SOURCE_WRITE(rdram,ctx,ctx->cop0_status) |= 0x10000; // Enable interrupts
    reo_source_entry.at(0x18d450u,0xdfbf0030u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d450u;
    SET_GPR_U64(ctx, 31, READ64(ADD32(GPR_U32(ctx, 29), 48)));
    // 0x18d454: 0x102d  daddu       $v0, $zero, $zero
    reo_source_entry.at(0x18d454u,0x0000102du);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d454u;
    SET_GPR_U64(ctx, 2, (uint64_t)GPR_U64(ctx, 0) + (uint64_t)GPR_U64(ctx, 0));
    reo_source_entry.at(0x18d458u,0x7bb20020u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d458u;
    SET_GPR_VEC(ctx, 18, READ128(ADD32(GPR_U32(ctx, 29), 32)));
    reo_source_entry.at(0x18d45cu,0x7bb10010u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d45cu;
    SET_GPR_VEC(ctx, 17, READ128(ADD32(GPR_U32(ctx, 29), 16)));
    reo_source_entry.at(0x18d460u,0x7bb00000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18d460u;
    SET_GPR_VEC(ctx, 16, READ128(ADD32(GPR_U32(ctx, 29), 0)));
    reo_source_entry.at(0x18d464u,0x03e00008u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D464u;
    {
        uint32_t jumpTarget = GPR_U32(ctx, 31);
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D468u;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x18D464u;
    reo_source_entry.at(0x18d468u,0x27bd0040u);
        SET_GPR_S32(ctx, 29, (int32_t)ADD32(GPR_U32(ctx, 29), 64));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = jumpTarget;
        switch (jumpTarget) {
            case 0x18D18Cu: goto label_18d18c;
            case 0x18D1E0u: goto label_18d1e0;
            case 0x18D1F8u: goto label_18d1f8;
            case 0x18D214u: goto label_18d214;
            case 0x18D254u: goto label_18d254;
            case 0x18D270u: goto label_18d270;
            case 0x18D2A8u: goto label_18d2a8;
            case 0x18D304u: goto label_18d304;
            case 0x18D374u: goto label_18d374;
            case 0x18D37Cu: goto label_18d37c;
            case 0x18D3C8u: goto label_18d3c8;
            case 0x18D448u: goto label_18d448;
            default: break;
        }
        return;
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18D46Cu;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = GPR_U32(ctx, 31); return;
}

} // namespace reo_irq_integer
