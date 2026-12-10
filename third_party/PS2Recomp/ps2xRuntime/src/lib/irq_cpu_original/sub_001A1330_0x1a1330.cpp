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
// Function: sub_001A1330
// Address: 0x1a1330 - 0x1a136c
void ReoCpuIrq_1a1330(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {
    reo_irq_integer::EntryScope reo_source_entry(runtime,ctx,&ReoCpuIrq_1a1330);
    if(reo_irq_integer::dispatchEntry(rdram,*ctx,*runtime,0x1a1330u))return;
    reo_source_entry.at(0x1a1330u,0x8c820000u);

#ifdef PS2_FUNCTION_LOG_TRACKER
    PS_LOG_ENTRY("ReoCpuIrq_1a1330");
#endif

    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1a1330u;
    reo_source_entry.at(0x1a1330u,0x8c820000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1a1330u;
    SET_GPR_S32(ctx, 2, (int32_t)READ32(ADD32(GPR_U32(ctx, 4), 0)));
    reo_source_entry.at(0x1a1334u,0x24a3ffffu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1a1334u;
    SET_GPR_S32(ctx, 3, (int32_t)ADD32(GPR_U32(ctx, 5), 4294967295));
    // 0x1a1338: 0x62082a  slt         $at, $v1, $v0
    reo_source_entry.at(0x1a1338u,0x0062082au);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1a1338u;
    SET_GPR_U64(ctx, 1, ((int64_t)GPR_S64(ctx, 3) < (int64_t)GPR_S64(ctx, 2)) ? 1 : 0);
    reo_source_entry.at(0x1a133cu,0x10200003u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1A133Cu;
    {
        const bool branch_taken_0x1a133c = (GPR_U64(ctx, 1) == GPR_U64(ctx, 0));
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1A1340u;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x1A133Cu;
            // 0x1a1340: 0x102d  daddu       $v0, $zero, $zero (Delay Slot)
    reo_source_entry.at(0x1a1340u,0x0000102du);
        SET_GPR_U64(ctx, 2, (uint64_t)GPR_U64(ctx, 0) + (uint64_t)GPR_U64(ctx, 0));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        if (branch_taken_0x1a133c) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1A134Cu;
            goto label_1a134c;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1A1344u;
    reo_source_entry.at(0x1a1344u,0x14a00003u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1A1344u;
    {
        const bool branch_taken_0x1a1344 = (GPR_U64(ctx, 5) != GPR_U64(ctx, 0));
        if (branch_taken_0x1a1344) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1A1354u;
            goto label_1a1354;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1A134Cu;
label_1a134c:
    reo_source_entry.at(0x1a134cu,0x10000005u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1A134Cu;
    {
        const bool branch_taken_0x1a134c = (GPR_U64(ctx, 0) == GPR_U64(ctx, 0));
        if (branch_taken_0x1a134c) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1A1364u;
            goto label_1a1364;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1A1354u;
label_1a1354:
    reo_source_entry.at(0x1a1354u,0x8c820008u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1a1354u;
    SET_GPR_S32(ctx, 2, (int32_t)READ32(ADD32(GPR_U32(ctx, 4), 8)));
    // 0x1a1358: 0x31900  sll         $v1, $v1, 4
    reo_source_entry.at(0x1a1358u,0x00031900u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1a1358u;
    SET_GPR_S32(ctx, 3, (int32_t)SLL32(GPR_U32(ctx, 3), 4));
    // 0x1a135c: 0x431021  addu        $v0, $v0, $v1
    reo_source_entry.at(0x1a135cu,0x00431021u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1a135cu;
    SET_GPR_S32(ctx, 2, (int32_t)ADD32(GPR_U32(ctx, 2), GPR_U32(ctx, 3)));
    reo_source_entry.at(0x1a1360u,0x8c420000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1a1360u;
    SET_GPR_S32(ctx, 2, (int32_t)READ32(ADD32(GPR_U32(ctx, 2), 0)));
label_1a1364:
    reo_source_entry.at(0x1a1364u,0x03e00008u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1A1364u;
    {
        uint32_t jumpTarget = GPR_U32(ctx, 31);
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = jumpTarget;
        switch (jumpTarget) {
            case 0x1A134Cu: goto label_1a134c;
            case 0x1A1354u: goto label_1a1354;
            case 0x1A1364u: goto label_1a1364;
            default: break;
        }
        return;
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1A136Cu;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = GPR_U32(ctx, 31); return;
}

} // namespace reo_irq_integer
