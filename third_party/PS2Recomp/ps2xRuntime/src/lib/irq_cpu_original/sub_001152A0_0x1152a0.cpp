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
// Function: sub_001152A0
// Address: 0x1152a0 - 0x1152c0
void ReoCpuIrq_1152a0(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {
    reo_irq_integer::EntryScope reo_source_entry(runtime,ctx,&ReoCpuIrq_1152a0);
    if(reo_irq_integer::dispatchEntry(rdram,*ctx,*runtime,0x1152a0u))return;
    reo_source_entry.at(0x1152a0u,0x27bdfff0u);

#ifdef PS2_FUNCTION_LOG_TRACKER
    PS_LOG_ENTRY("ReoCpuIrq_1152a0");
#endif

    switch (REO_SOURCE_READ(ctx,ctx->pc)) {
        case 0x1152b0u: goto label_1152b0;
        default: break;
    }

    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1152a0u;
    reo_source_entry.at(0x1152a0u,0x27bdfff0u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1152a0u;
    SET_GPR_S32(ctx, 29, (int32_t)ADD32(GPR_U32(ctx, 29), 4294967280));
    reo_source_entry.at(0x1152a4u,0xffbf0000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1152a4u;
    WRITE64(ADD32(GPR_U32(ctx, 29), 0), GPR_U64(ctx, 31));
    reo_source_entry.at(0x1152a8u,0x0c0450f0u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1152A8u;
    SET_GPR_U32(ctx, 31, 0x1152B0u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1143C0u;
    if (reo_irq_integer::hasFunction(*runtime,0x1143C0u)) {
        auto targetFn = reo_irq_integer::lookupFunction(*runtime,0x1143C0u);
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        targetFn(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1152B0u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x1152B0u) { return; }
    } else {
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        ReoCpuIrq_1143c0(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1152B0u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x1152B0u) { return; }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1152B0u;
label_1152b0:
    // 0x1152b0: 0xf  sync
    reo_source_entry.at(0x1152b0u,0x0000000fu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1152b0u;
    // SYNC instruction - memory barrier
// In recompiled code, we don't need explicit memory barriers
    reo_source_entry.at(0x1152b4u,0xdfbf0000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1152b4u;
    SET_GPR_U64(ctx, 31, READ64(ADD32(GPR_U32(ctx, 29), 0)));
    reo_source_entry.at(0x1152b8u,0x03e00008u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1152B8u;
    {
        uint32_t jumpTarget = GPR_U32(ctx, 31);
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1152BCu;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x1152B8u;
    reo_source_entry.at(0x1152bcu,0x27bd0010u);
        SET_GPR_S32(ctx, 29, (int32_t)ADD32(GPR_U32(ctx, 29), 16));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = jumpTarget;
        switch (jumpTarget) {
            case 0x1152B0u: goto label_1152b0;
            default: break;
        }
        return;
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1152C0u;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = GPR_U32(ctx, 31); return;
}

} // namespace reo_irq_integer
