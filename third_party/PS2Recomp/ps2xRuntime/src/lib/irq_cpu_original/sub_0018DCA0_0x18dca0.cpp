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
// Function: sub_0018DCA0
// Address: 0x18dca0 - 0x18dcb0
void ReoCpuIrq_18dca0(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {
    reo_irq_integer::EntryScope reo_source_entry(runtime,ctx,&ReoCpuIrq_18dca0);
    if(reo_irq_integer::dispatchEntry(rdram,*ctx,*runtime,0x18dca0u))return;
    reo_source_entry.at(0x18dca0u,0x0806835cu);

#ifdef PS2_FUNCTION_LOG_TRACKER
    PS_LOG_ENTRY("ReoCpuIrq_18dca0");
#endif

    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18dca0u;
    reo_source_entry.at(0x18dca0u,0x0806835cu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18DCA0u;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1A0D70u;
    if (reo_irq_integer::hasFunction(*runtime,0x1A0D70u)) {
        auto targetFn = reo_irq_integer::lookupFunction(*runtime,0x1A0D70u);
        targetFn(rdram, ctx, runtime); return;
    } else {
        ReoCpuIrq_1a0d70(rdram, ctx, runtime); return;
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18DCA8u;
    // 0x18dca8: 0x0  nop
    reo_source_entry.at(0x18dca8u,0x00000000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18dca8u;
    // NOP
    // 0x18dcac: 0x0  nop
    reo_source_entry.at(0x18dcacu,0x00000000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x18dcacu;
    // NOP
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = GPR_U32(ctx, 31); return;
}

} // namespace reo_irq_integer
