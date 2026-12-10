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
// Function: sub_0011D6B8
// Address: 0x11d6b8 - 0x11d6d0
void ReoCpuIrq_11d6b8(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {
    reo_irq_integer::EntryScope reo_source_entry(runtime,ctx,&ReoCpuIrq_11d6b8);
    if(reo_irq_integer::dispatchEntry(rdram,*ctx,*runtime,0x11d6b8u))return;
    reo_source_entry.at(0x11d6b8u,0x40026000u);

#ifdef PS2_FUNCTION_LOG_TRACKER
    PS_LOG_ENTRY("ReoCpuIrq_11d6b8");
#endif

    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d6b8u;
    reo_source_entry.at(0x11d6b8u,0x40026000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d6b8u;
    SET_GPR_S32(ctx, 2, (int32_t)REO_SOURCE_READ(ctx,ctx->cop0_status));
    reo_source_entry.at(0x11d6bcu,0x3c030001u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d6bcu;
    SET_GPR_S32(ctx, 3, (int32_t)((uint32_t)1 << 16));
    // 0x11d6c0: 0x431024  and         $v0, $v0, $v1
    reo_source_entry.at(0x11d6c0u,0x00431024u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d6c0u;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 2) & GPR_U64(ctx, 3));
    reo_source_entry.at(0x11d6c4u,0x42000038u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11d6c4u;
    REO_SOURCE_WRITE(rdram,ctx,ctx->cop0_status) |= 0x10000; // Enable interrupts
    reo_source_entry.at(0x11d6c8u,0x03e00008u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11D6C8u;
    {
        uint32_t jumpTarget = GPR_U32(ctx, 31);
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11D6CCu;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x11D6C8u;
            // 0x11d6cc: 0x2102b  sltu        $v0, $zero, $v0 (Delay Slot)
    reo_source_entry.at(0x11d6ccu,0x0002102bu);
        SET_GPR_U64(ctx, 2, ((uint64_t)GPR_U64(ctx, 0) < (uint64_t)GPR_U64(ctx, 2)) ? 1 : 0);
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = jumpTarget;
        return;
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x11D6D0u;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = GPR_U32(ctx, 31); return;
}

} // namespace reo_irq_integer
