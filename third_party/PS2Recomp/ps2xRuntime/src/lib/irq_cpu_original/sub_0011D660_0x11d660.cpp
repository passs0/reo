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
// Function: sub_0011D660
// Address: 0x11d660 - 0x11d6b8
void ReoCpuIrq_11d660(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {
    reo_irq_integer::EntryScope reo_source_entry(runtime,ctx,&ReoCpuIrq_11d660);
    if(reo_irq_integer::dispatchEntry(rdram,*ctx,*runtime,0x11d660u))return;
    reo_source_entry.at(0x11d660u,0x40036000u);

#ifdef PS2_FUNCTION_LOG_TRACKER
    PS_LOG_ENTRY("ReoCpuIrq_11d660");
#endif

    switch (REO_SOURCE_READ(ctx,ctx->pc)) {
        case 0x11d678u: goto label_11d678;
        default: break;
    }

    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d660u;
    reo_source_entry.at(0x11d660u,0x40036000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d660u;
    SET_GPR_S32(ctx, 3, (int32_t)REO_SOURCE_READ(ctx,ctx->cop0_status));
    reo_source_entry.at(0x11d664u,0x3c020001u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d664u;
    SET_GPR_S32(ctx, 2, (int32_t)((uint32_t)1 << 16));
    // 0x11d668: 0x621824  and         $v1, $v1, $v0
    reo_source_entry.at(0x11d668u,0x00621824u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d668u;
    SET_GPR_U64(ctx, 3, GPR_U64(ctx, 3) & GPR_U64(ctx, 2));
    reo_source_entry.at(0x11d66cu,0x1060000du);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11D66Cu;
    {
        const bool branch_taken_0x11d66c = (GPR_U64(ctx, 3) == GPR_U64(ctx, 0));
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11D670u;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x11D66Cu;
            // 0x11d670: 0x3202b  sltu        $a0, $zero, $v1 (Delay Slot)
    reo_source_entry.at(0x11d670u,0x0003202bu);
        SET_GPR_U64(ctx, 4, ((uint64_t)GPR_U64(ctx, 0) < (uint64_t)GPR_U64(ctx, 3)) ? 1 : 0);
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        if (branch_taken_0x11d66c) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11D6A4u;
            goto label_11d6a4;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11D674u;
    // 0x11d674: 0x0  nop
    reo_source_entry.at(0x11d674u,0x00000000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d674u;
    // NOP
label_11d678:
    reo_source_entry.at(0x11d678u,0x42000039u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d678u;
    REO_SOURCE_WRITE(rdram,ctx,ctx->cop0_status) &= ~0x10000; // Disable interrupts
    // 0x11d67c: 0x40f  sync.p
    reo_source_entry.at(0x11d67cu,0x0000040fu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d67cu;
    // SYNC instruction - memory barrier
// In recompiled code, we don't need explicit memory barriers
    reo_source_entry.at(0x11d680u,0x40026000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d680u;
    SET_GPR_S32(ctx, 2, (int32_t)REO_SOURCE_READ(ctx,ctx->cop0_status));
    reo_source_entry.at(0x11d684u,0x3c030001u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d684u;
    SET_GPR_S32(ctx, 3, (int32_t)((uint32_t)1 << 16));
    // 0x11d688: 0x431024  and         $v0, $v0, $v1
    reo_source_entry.at(0x11d688u,0x00431024u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d688u;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 2) & GPR_U64(ctx, 3));
    // 0x11d68c: 0x0  nop
    reo_source_entry.at(0x11d68cu,0x00000000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d68cu;
    // NOP
    // 0x11d690: 0x0  nop
    reo_source_entry.at(0x11d690u,0x00000000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d690u;
    // NOP
    reo_source_entry.at(0x11d694u,0x1440fff8u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11D694u;
    {
        const bool branch_taken_0x11d694 = (GPR_U64(ctx, 2) != GPR_U64(ctx, 0));
        if (branch_taken_0x11d694) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11D678u;
            if (runtime->shouldPreemptGuestExecution()) {
                return;
            }
            goto label_11d678;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11D69Cu;
    reo_source_entry.at(0x11d69cu,0x03e00008u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11D69Cu;
    {
        uint32_t jumpTarget = GPR_U32(ctx, 31);
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11D6A0u;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x11D69Cu;
            // 0x11d6a0: 0x80102d  daddu       $v0, $a0, $zero (Delay Slot)
    reo_source_entry.at(0x11d6a0u,0x0080102du);
        SET_GPR_U64(ctx, 2, (uint64_t)GPR_U64(ctx, 4) + (uint64_t)GPR_U64(ctx, 0));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = jumpTarget;
        switch (jumpTarget) {
            case 0x11D678u: goto label_11d678;
            case 0x11D6A4u: goto label_11d6a4;
            default: break;
        }
        return;
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11D6A4u;
label_11d6a4:
    // 0x11d6a4: 0x202d  daddu       $a0, $zero, $zero
    reo_source_entry.at(0x11d6a4u,0x0000202du);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d6a4u;
    SET_GPR_U64(ctx, 4, (uint64_t)GPR_U64(ctx, 0) + (uint64_t)GPR_U64(ctx, 0));
    // 0x11d6a8: 0x80102d  daddu       $v0, $a0, $zero
    reo_source_entry.at(0x11d6a8u,0x0080102du);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d6a8u;
    SET_GPR_U64(ctx, 2, (uint64_t)GPR_U64(ctx, 4) + (uint64_t)GPR_U64(ctx, 0));
    reo_source_entry.at(0x11d6acu,0x03e00008u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11D6ACu;
    {
        uint32_t jumpTarget = GPR_U32(ctx, 31);
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = jumpTarget;
        switch (jumpTarget) {
            case 0x11D678u: goto label_11d678;
            case 0x11D6A4u: goto label_11d6a4;
            default: break;
        }
        return;
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11D6B4u;
    // 0x11d6b4: 0x0  nop
    reo_source_entry.at(0x11d6b4u,0x00000000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d6b4u;
    // NOP
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = GPR_U32(ctx, 31); return;
}

} // namespace reo_irq_integer
