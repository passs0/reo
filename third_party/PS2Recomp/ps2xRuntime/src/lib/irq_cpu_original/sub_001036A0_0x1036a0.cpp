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
// Function: sub_001036A0
// Address: 0x1036a0 - 0x103750
void ReoCpuIrq_1036a0(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {
    reo_irq_integer::EntryScope reo_source_entry(runtime,ctx,&ReoCpuIrq_1036a0);
    if(reo_irq_integer::dispatchEntry(rdram,*ctx,*runtime,0x1036a0u))return;
    reo_source_entry.at(0x1036a0u,0x27bdffd0u);

#ifdef PS2_FUNCTION_LOG_TRACKER
    PS_LOG_ENTRY("ReoCpuIrq_1036a0");
#endif

    switch (REO_SOURCE_READ(ctx,ctx->pc)) {
        case 0x1036b8u: goto label_1036b8;
        case 0x103720u: goto label_103720;
        default: break;
    }

    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036a0u;
    reo_source_entry.at(0x1036a0u,0x27bdffd0u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036a0u;
    SET_GPR_S32(ctx, 29, (int32_t)ADD32(GPR_U32(ctx, 29), 4294967248));
    reo_source_entry.at(0x1036a4u,0xffb10010u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036a4u;
    WRITE64(ADD32(GPR_U32(ctx, 29), 16), GPR_U64(ctx, 17));
    reo_source_entry.at(0x1036a8u,0xffbf0020u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036a8u;
    WRITE64(ADD32(GPR_U32(ctx, 29), 32), GPR_U64(ctx, 31));
    // 0x1036ac: 0x80882d  daddu       $s1, $a0, $zero
    reo_source_entry.at(0x1036acu,0x0080882du);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036acu;
    SET_GPR_U64(ctx, 17, (uint64_t)GPR_U64(ctx, 4) + (uint64_t)GPR_U64(ctx, 0));
    reo_source_entry.at(0x1036b0u,0x0c047598u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036B0u;
    SET_GPR_U32(ctx, 31, 0x1036B8u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036B4u;
    REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x1036B0u;
    reo_source_entry.at(0x1036b4u,0xffb00000u);
        WRITE64(ADD32(GPR_U32(ctx, 29), 0), GPR_U64(ctx, 16));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11D660u;
    if (reo_irq_integer::hasFunction(*runtime,0x11D660u)) {
        auto targetFn = reo_irq_integer::lookupFunction(*runtime,0x11D660u);
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        targetFn(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036B8u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x1036B8u) { return; }
    } else {
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        ReoCpuIrq_11d660(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036B8u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x1036B8u) { return; }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036B8u;
label_1036b8:
    // 0x1036b8: 0x40382d  daddu       $a3, $v0, $zero
    reo_source_entry.at(0x1036b8u,0x0040382du);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036b8u;
    SET_GPR_U64(ctx, 7, (uint64_t)GPR_U64(ctx, 2) + (uint64_t)GPR_U64(ctx, 0));
    reo_source_entry.at(0x1036bcu,0x3c040001u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036bcu;
    SET_GPR_S32(ctx, 4, (int32_t)((uint32_t)1 << 16));
    reo_source_entry.at(0x1036c0u,0x3c021000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036c0u;
    SET_GPR_S32(ctx, 2, (int32_t)((uint32_t)4096 << 16));
    reo_source_entry.at(0x1036c4u,0x3442f520u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036c4u;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 2) | (uint64_t)(uint16_t)62752);
    reo_source_entry.at(0x1036c8u,0x8c460000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036c8u;
    SET_GPR_S32(ctx, 6, (int32_t)reo_irq_integer::mmioLoad32(*runtime,rdram, ctx, ADD32(GPR_U32(ctx, 2), 0))); // MMIO: 0x10000000
    // 0x1036cc: 0xc41824  and         $v1, $a2, $a0
    reo_source_entry.at(0x1036ccu,0x00c41824u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036ccu;
    SET_GPR_U64(ctx, 3, GPR_U64(ctx, 6) & GPR_U64(ctx, 4));
    reo_source_entry.at(0x1036d0u,0x14600005u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036D0u;
    {
        const bool branch_taken_0x1036d0 = (GPR_U64(ctx, 3) != GPR_U64(ctx, 0));
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036D4u;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x1036D0u;
    reo_source_entry.at(0x1036d4u,0x3c021000u);
        SET_GPR_S32(ctx, 2, (int32_t)((uint32_t)4096 << 16));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        if (branch_taken_0x1036d0) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036E8u;
            goto label_1036e8;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036D8u;
    // 0x1036d8: 0xc41825  or          $v1, $a2, $a0
    reo_source_entry.at(0x1036d8u,0x00c41825u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036d8u;
    SET_GPR_U64(ctx, 3, GPR_U64(ctx, 6) | GPR_U64(ctx, 4));
    reo_source_entry.at(0x1036dcu,0x3442f590u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036dcu;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 2) | (uint64_t)(uint16_t)62864);
    reo_source_entry.at(0x1036e0u,0xac430000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036e0u;
    reo_irq_integer::mmioStore32(*runtime,rdram, ctx, ADD32(GPR_U32(ctx, 2), 0), GPR_U32(ctx, 3)); // MMIO: 0x10000000
    reo_source_entry.at(0x1036e4u,0x3c021000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036e4u;
    SET_GPR_S32(ctx, 2, (int32_t)((uint32_t)4096 << 16));
label_1036e8:
    reo_source_entry.at(0x1036e8u,0x3c04ffffu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036e8u;
    SET_GPR_S32(ctx, 4, (int32_t)((uint32_t)65535 << 16));
    reo_source_entry.at(0x1036ecu,0x3442e000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036ecu;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 2) | (uint64_t)(uint16_t)57344);
    reo_source_entry.at(0x1036f0u,0x3484feffu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036f0u;
    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 4) | (uint64_t)(uint16_t)65279);
    reo_source_entry.at(0x1036f4u,0x8c450000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036f4u;
    SET_GPR_S32(ctx, 5, (int32_t)reo_irq_integer::mmioLoad32(*runtime,rdram, ctx, ADD32(GPR_U32(ctx, 2), 0))); // MMIO: 0x10000000
    reo_source_entry.at(0x1036f8u,0x3c031000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036f8u;
    SET_GPR_S32(ctx, 3, (int32_t)((uint32_t)4096 << 16));
    reo_source_entry.at(0x1036fcu,0x8e300000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036fcu;
    SET_GPR_S32(ctx, 16, (int32_t)READ32(ADD32(GPR_U32(ctx, 17), 0)));
    reo_source_entry.at(0x103700u,0x3463f590u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103700u;
    SET_GPR_U64(ctx, 3, GPR_U64(ctx, 3) | (uint64_t)(uint16_t)62864);
    reo_source_entry.at(0x103704u,0x02042024u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103704u;
    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 16) & GPR_U64(ctx, 4));
    reo_source_entry.at(0x103708u,0xae240000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103708u;
    WRITE32(ADD32(GPR_U32(ctx, 17), 0), GPR_U32(ctx, 4));
    reo_source_entry.at(0x10370cu,0xac660000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x10370cu;
    reo_irq_integer::mmioStore32(*runtime,rdram, ctx, ADD32(GPR_U32(ctx, 3), 0), GPR_U32(ctx, 6)); // MMIO: 0x10000000
    reo_source_entry.at(0x103710u,0x10e00004u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103710u;
    {
        const bool branch_taken_0x103710 = (GPR_U64(ctx, 7) == GPR_U64(ctx, 0));
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103714u;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x103710u;
    reo_source_entry.at(0x103714u,0x0200102du);
        SET_GPR_U64(ctx, 2, (uint64_t)GPR_U64(ctx, 16) + (uint64_t)GPR_U64(ctx, 0));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        if (branch_taken_0x103710) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103724u;
            goto label_103724;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103718u;
    reo_source_entry.at(0x103718u,0x0c0475aeu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103718u;
    SET_GPR_U32(ctx, 31, 0x103720u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11D6B8u;
    if (reo_irq_integer::hasFunction(*runtime,0x11D6B8u)) {
        auto targetFn = reo_irq_integer::lookupFunction(*runtime,0x11D6B8u);
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        targetFn(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103720u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x103720u) { return; }
    } else {
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        ReoCpuIrq_11d6b8(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103720u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x103720u) { return; }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103720u;
label_103720:
    reo_source_entry.at(0x103720u,0x0200102du);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103720u;
    SET_GPR_U64(ctx, 2, (uint64_t)GPR_U64(ctx, 16) + (uint64_t)GPR_U64(ctx, 0));
label_103724:
    reo_source_entry.at(0x103724u,0xdfbf0020u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103724u;
    SET_GPR_U64(ctx, 31, READ64(ADD32(GPR_U32(ctx, 29), 32)));
    reo_source_entry.at(0x103728u,0xdfb10010u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103728u;
    SET_GPR_U64(ctx, 17, READ64(ADD32(GPR_U32(ctx, 29), 16)));
    reo_source_entry.at(0x10372cu,0xdfb00000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x10372cu;
    SET_GPR_U64(ctx, 16, READ64(ADD32(GPR_U32(ctx, 29), 0)));
    reo_source_entry.at(0x103730u,0x03e00008u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103730u;
    {
        uint32_t jumpTarget = GPR_U32(ctx, 31);
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103734u;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x103730u;
    reo_source_entry.at(0x103734u,0x27bd0030u);
        SET_GPR_S32(ctx, 29, (int32_t)ADD32(GPR_U32(ctx, 29), 48));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = jumpTarget;
        switch (jumpTarget) {
            case 0x1036B8u: goto label_1036b8;
            case 0x1036E8u: goto label_1036e8;
            case 0x103720u: goto label_103720;
            case 0x103724u: goto label_103724;
            default: break;
        }
        return;
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103738u;
    reo_source_entry.at(0x103738u,0x8c820000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103738u;
    SET_GPR_S32(ctx, 2, (int32_t)READ32(ADD32(GPR_U32(ctx, 4), 0)));
    reo_source_entry.at(0x10373cu,0xac850000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x10373cu;
    WRITE32(ADD32(GPR_U32(ctx, 4), 0), GPR_U32(ctx, 5));
    // 0x103740: 0x21202  srl         $v0, $v0, 8
    reo_source_entry.at(0x103740u,0x00021202u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103740u;
    SET_GPR_S32(ctx, 2, (int32_t)SRL32(GPR_U32(ctx, 2), 8));
    reo_source_entry.at(0x103744u,0x03e00008u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103744u;
    {
        uint32_t jumpTarget = GPR_U32(ctx, 31);
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103748u;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x103744u;
    reo_source_entry.at(0x103748u,0x30420001u);
        SET_GPR_U64(ctx, 2, GPR_U64(ctx, 2) & (uint64_t)(uint16_t)1);
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = jumpTarget;
        switch (jumpTarget) {
            case 0x1036B8u: goto label_1036b8;
            case 0x1036E8u: goto label_1036e8;
            case 0x103720u: goto label_103720;
            case 0x103724u: goto label_103724;
            default: break;
        }
        return;
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x10374Cu;
    // 0x10374c: 0x0  nop
    reo_source_entry.at(0x10374cu,0x00000000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x10374cu;
    // NOP
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = GPR_U32(ctx, 31); return;
}

} // namespace reo_irq_integer
