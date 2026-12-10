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
// Function: sub_001A0D70
// Address: 0x1a0d70 - 0x1a0d80
void ReoCpuIrq_1a0d70(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {
    reo_irq_integer::EntryScope reo_source_entry(runtime,ctx,&ReoCpuIrq_1a0d70);
    if(reo_irq_integer::dispatchEntry(rdram,*ctx,*runtime,0x1a0d70u))return;
    reo_source_entry.at(0x1a0d70u,0x0080282du);

#ifdef PS2_FUNCTION_LOG_TRACKER
    PS_LOG_ENTRY("ReoCpuIrq_1a0d70");
#endif

    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1a0d70u;

    // 0x1a0d70: 0x80282d  daddu       $a1, $a0, $zero
    reo_source_entry.at(0x1a0d70u,0x0080282du);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1a0d70u;
    SET_GPR_U64(ctx, 5, (uint64_t)GPR_U64(ctx, 4) + (uint64_t)GPR_U64(ctx, 0));
    reo_source_entry.at(0x1a0d74u,0x3c04002bu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1a0d74u;
    SET_GPR_S32(ctx, 4, (int32_t)((uint32_t)43 << 16));
    reo_source_entry.at(0x1a0d78u,0x080684ccu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1A0D78u;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1A0D7Cu;
    REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x1A0D78u;
    reo_source_entry.at(0x1a0d7cu,0x2484fef0u);
        SET_GPR_S32(ctx, 4, (int32_t)ADD32(GPR_U32(ctx, 4), 4294967024));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1A1330u;
    if (reo_irq_integer::hasFunction(*runtime,0x1A1330u)) {
        auto targetFn = reo_irq_integer::lookupFunction(*runtime,0x1A1330u);
        targetFn(rdram, ctx, runtime); return;
    } else {
        ReoCpuIrq_1a1330(rdram, ctx, runtime); return;
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1A0D80u;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = GPR_U32(ctx, 31); return;
}

} // namespace reo_irq_integer
