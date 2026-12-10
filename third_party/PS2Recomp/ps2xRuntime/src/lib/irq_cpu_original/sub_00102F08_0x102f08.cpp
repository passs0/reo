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
// Function: sub_00102F08
// Address: 0x102f08 - 0x102f78
void ReoCpuIrq_102f08(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {
    reo_irq_integer::EntryScope reo_source_entry(runtime,ctx,&ReoCpuIrq_102f08);
    if(reo_irq_integer::dispatchEntry(rdram,*ctx,*runtime,0x102f08u))return;
    reo_source_entry.at(0x102f08u,0x27bdffc0u);

#ifdef PS2_FUNCTION_LOG_TRACKER
    PS_LOG_ENTRY("ReoCpuIrq_102f08");
#endif

    switch (REO_SOURCE_READ(ctx,ctx->pc)) {
        case 0x102f38u: goto label_102f38;
        case 0x102f48u: goto label_102f48;
        case 0x102f50u: goto label_102f50;
        default: break;
    }

    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102f08u;
    reo_source_entry.at(0x102f08u,0x27bdffc0u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102f08u;
    SET_GPR_S32(ctx, 29, (int32_t)ADD32(GPR_U32(ctx, 29), 4294967232));
    reo_source_entry.at(0x102f0cu,0xffb10010u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102f0cu;
    WRITE64(ADD32(GPR_U32(ctx, 29), 16), GPR_U64(ctx, 17));
    reo_source_entry.at(0x102f10u,0xffb00000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102f10u;
    WRITE64(ADD32(GPR_U32(ctx, 29), 0), GPR_U64(ctx, 16));
    reo_source_entry.at(0x102f14u,0x3c110100u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102f14u;
    SET_GPR_S32(ctx, 17, (int32_t)((uint32_t)256 << 16));
    reo_source_entry.at(0x102f18u,0xffbf0030u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102f18u;
    WRITE64(ADD32(GPR_U32(ctx, 29), 48), GPR_U64(ctx, 31));
    // 0x102f1c: 0x80802d  daddu       $s0, $a0, $zero
    reo_source_entry.at(0x102f1cu,0x0080802du);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102f1cu;
    SET_GPR_U64(ctx, 16, (uint64_t)GPR_U64(ctx, 4) + (uint64_t)GPR_U64(ctx, 0));
    reo_source_entry.at(0x102f20u,0xffb20020u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102f20u;
    WRITE64(ADD32(GPR_U32(ctx, 29), 32), GPR_U64(ctx, 18));
    reo_source_entry.at(0x102f24u,0x8e020000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102f24u;
    SET_GPR_S32(ctx, 2, (int32_t)READ32(ADD32(GPR_U32(ctx, 16), 0)));
    reo_source_entry.at(0x102f28u,0x30420100u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102f28u;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 2) & (uint64_t)(uint16_t)256);
    reo_source_entry.at(0x102f2cu,0x1040000cu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F2Cu;
    {
        const bool branch_taken_0x102f2c = (GPR_U64(ctx, 2) == GPR_U64(ctx, 0));
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F30u;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x102F2Cu;
    reo_source_entry.at(0x102f30u,0x3c120023u);
        SET_GPR_S32(ctx, 18, (int32_t)((uint32_t)35 << 16));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        if (branch_taken_0x102f2c) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F60u;
            goto label_102f60;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F34u;
    reo_source_entry.at(0x102f34u,0x2631ffffu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102f34u;
    SET_GPR_S32(ctx, 17, (int32_t)ADD32(GPR_U32(ctx, 17), 4294967295));
label_102f38:
    reo_source_entry.at(0x102f38u,0x06210005u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F38u;
    {
        const bool branch_taken_0x102f38 = (GPR_S64(ctx, 17) >= 0);
        if (branch_taken_0x102f38) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F50u;
            goto label_102f50;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F40u;
    reo_source_entry.at(0x102f40u,0x0c045a12u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F40u;
    SET_GPR_U32(ctx, 31, 0x102F48u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F44u;
    REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x102F40u;
    reo_source_entry.at(0x102f44u,0x264476f8u);
        SET_GPR_S32(ctx, 4, (int32_t)ADD32(GPR_U32(ctx, 18), 30456));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x116848u;
    if (reo_irq_integer::hasFunction(*runtime,0x116848u)) {
        auto targetFn = reo_irq_integer::lookupFunction(*runtime,0x116848u);
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        targetFn(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F48u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x102F48u) { return; }
    } else {
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        sub_00116848_0x116848(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F48u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x102F48u) { return; }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F48u;
label_102f48:
    reo_source_entry.at(0x102f48u,0x0c040da8u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F48u;
    SET_GPR_U32(ctx, 31, 0x102F50u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F4Cu;
    REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x102F48u;
    reo_source_entry.at(0x102f4cu,0x0200202du);
        SET_GPR_U64(ctx, 4, (uint64_t)GPR_U64(ctx, 16) + (uint64_t)GPR_U64(ctx, 0));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1036A0u;
    if (reo_irq_integer::hasFunction(*runtime,0x1036A0u)) {
        auto targetFn = reo_irq_integer::lookupFunction(*runtime,0x1036A0u);
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        targetFn(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F50u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x102F50u) { return; }
    } else {
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        ReoCpuIrq_1036a0(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F50u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x102F50u) { return; }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F50u;
label_102f50:
    reo_source_entry.at(0x102f50u,0x8e020000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102f50u;
    SET_GPR_S32(ctx, 2, (int32_t)READ32(ADD32(GPR_U32(ctx, 16), 0)));
    reo_source_entry.at(0x102f54u,0x30420100u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102f54u;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 2) & (uint64_t)(uint16_t)256);
    reo_source_entry.at(0x102f58u,0x1440fff7u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F58u;
    {
        const bool branch_taken_0x102f58 = (GPR_U64(ctx, 2) != GPR_U64(ctx, 0));
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F5Cu;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x102F58u;
    reo_source_entry.at(0x102f5cu,0x2631ffffu);
        SET_GPR_S32(ctx, 17, (int32_t)ADD32(GPR_U32(ctx, 17), 4294967295));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        if (branch_taken_0x102f58) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F38u;
            if (runtime->shouldPreemptGuestExecution()) {
                return;
            }
            goto label_102f38;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F60u;
label_102f60:
    reo_source_entry.at(0x102f60u,0xdfbf0030u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102f60u;
    SET_GPR_U64(ctx, 31, READ64(ADD32(GPR_U32(ctx, 29), 48)));
    reo_source_entry.at(0x102f64u,0xdfb20020u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102f64u;
    SET_GPR_U64(ctx, 18, READ64(ADD32(GPR_U32(ctx, 29), 32)));
    reo_source_entry.at(0x102f68u,0xdfb10010u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102f68u;
    SET_GPR_U64(ctx, 17, READ64(ADD32(GPR_U32(ctx, 29), 16)));
    reo_source_entry.at(0x102f6cu,0xdfb00000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102f6cu;
    SET_GPR_U64(ctx, 16, READ64(ADD32(GPR_U32(ctx, 29), 0)));
    reo_source_entry.at(0x102f70u,0x03e00008u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F70u;
    {
        uint32_t jumpTarget = GPR_U32(ctx, 31);
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F74u;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x102F70u;
    reo_source_entry.at(0x102f74u,0x27bd0040u);
        SET_GPR_S32(ctx, 29, (int32_t)ADD32(GPR_U32(ctx, 29), 64));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = jumpTarget;
        switch (jumpTarget) {
            case 0x102F38u: goto label_102f38;
            case 0x102F48u: goto label_102f48;
            case 0x102F50u: goto label_102f50;
            case 0x102F60u: goto label_102f60;
            default: break;
        }
        return;
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F78u;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = GPR_U32(ctx, 31); return;
}

} // namespace reo_irq_integer
