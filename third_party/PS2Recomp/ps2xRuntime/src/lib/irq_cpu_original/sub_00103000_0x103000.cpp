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
// Function: sub_00103000
// Address: 0x103000 - 0x103028
void ReoCpuIrq_103000(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {
    reo_irq_integer::EntryScope reo_source_entry(runtime,ctx,&ReoCpuIrq_103000);
    if(reo_irq_integer::dispatchEntry(rdram,*ctx,*runtime,0x103000u))return;
    reo_source_entry.at(0x103000u,0x24030007u);

#ifdef PS2_FUNCTION_LOG_TRACKER
    PS_LOG_ENTRY("ReoCpuIrq_103000");
#endif

    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103000u;
    reo_source_entry.at(0x103000u,0x24030007u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103000u;
    SET_GPR_S32(ctx, 3, (int32_t)ADD32(GPR_U32(ctx, 0), 7));
    // 0x103004: 0x41702  srl         $v0, $a0, 28
    reo_source_entry.at(0x103004u,0x00041702u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103004u;
    SET_GPR_S32(ctx, 2, (int32_t)SRL32(GPR_U32(ctx, 4), 28));
    reo_source_entry.at(0x103008u,0x14430005u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103008u;
    {
        const bool branch_taken_0x103008 = (GPR_U64(ctx, 2) != GPR_U64(ctx, 3));
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x10300Cu;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x103008u;
    reo_source_entry.at(0x10300cu,0x3c020fffu);
        SET_GPR_S32(ctx, 2, (int32_t)((uint32_t)4095 << 16));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        if (branch_taken_0x103008) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103020u;
            goto label_103020;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103010u;
    reo_source_entry.at(0x103010u,0x3c038000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103010u;
    SET_GPR_S32(ctx, 3, (int32_t)((uint32_t)32768 << 16));
    reo_source_entry.at(0x103014u,0x3442ffffu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103014u;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 2) | (uint64_t)(uint16_t)65535);
    // 0x103018: 0x822024  and         $a0, $a0, $v0
    reo_source_entry.at(0x103018u,0x00822024u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103018u;
    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 4) & GPR_U64(ctx, 2));
    // 0x10301c: 0x832025  or          $a0, $a0, $v1
    reo_source_entry.at(0x10301cu,0x00832025u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x10301cu;
    SET_GPR_U64(ctx, 4, GPR_U64(ctx, 4) | GPR_U64(ctx, 3));
label_103020:
    reo_source_entry.at(0x103020u,0x03e00008u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103020u;
    {
        uint32_t jumpTarget = GPR_U32(ctx, 31);
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103024u;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x103020u;
            // 0x103024: 0x80102d  daddu       $v0, $a0, $zero (Delay Slot)
    reo_source_entry.at(0x103024u,0x0080102du);
        SET_GPR_U64(ctx, 2, (uint64_t)GPR_U64(ctx, 4) + (uint64_t)GPR_U64(ctx, 0));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = jumpTarget;
        switch (jumpTarget) {
            case 0x103020u: goto label_103020;
            default: break;
        }
        return;
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103028u;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = GPR_U32(ctx, 31); return;
}

} // namespace reo_irq_integer
