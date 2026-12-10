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
// Function: sub_00103390
// Address: 0x103390 - 0x1033f8
void ReoCpuIrq_103390(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {
    reo_irq_integer::EntryScope reo_source_entry(runtime,ctx,&ReoCpuIrq_103390);
    if(reo_irq_integer::dispatchEntry(rdram,*ctx,*runtime,0x103390u))return;
    reo_source_entry.at(0x103390u,0x27bdffd0u);

#ifdef PS2_FUNCTION_LOG_TRACKER
    PS_LOG_ENTRY("ReoCpuIrq_103390");
#endif

    switch (REO_SOURCE_READ(ctx,ctx->pc)) {
        case 0x1033acu: goto label_1033ac;
        case 0x1033b8u: goto label_1033b8;
        default: break;
    }

    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103390u;
    reo_source_entry.at(0x103390u,0x27bdffd0u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103390u;
    SET_GPR_S32(ctx, 29, (int32_t)ADD32(GPR_U32(ctx, 29), 4294967248));
    reo_source_entry.at(0x103394u,0xffb00000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103394u;
    WRITE64(ADD32(GPR_U32(ctx, 29), 0), GPR_U64(ctx, 16));
    // 0x103398: 0x80802d  daddu       $s0, $a0, $zero
    reo_source_entry.at(0x103398u,0x0080802du);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103398u;
    SET_GPR_U64(ctx, 16, (uint64_t)GPR_U64(ctx, 4) + (uint64_t)GPR_U64(ctx, 0));
    reo_source_entry.at(0x10339cu,0xffb10010u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x10339cu;
    WRITE64(ADD32(GPR_U32(ctx, 29), 16), GPR_U64(ctx, 17));
    reo_source_entry.at(0x1033a0u,0xffbf0020u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033a0u;
    WRITE64(ADD32(GPR_U32(ctx, 29), 32), GPR_U64(ctx, 31));
    reo_source_entry.at(0x1033a4u,0x0c040c00u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033A4u;
    SET_GPR_U32(ctx, 31, 0x1033ACu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033A8u;
    REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x1033A4u;
            // 0x1033a8: 0xa0202d  daddu       $a0, $a1, $zero (Delay Slot)
    reo_source_entry.at(0x1033a8u,0x00a0202du);
        SET_GPR_U64(ctx, 4, (uint64_t)GPR_U64(ctx, 5) + (uint64_t)GPR_U64(ctx, 0));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x103000u;
    if (reo_irq_integer::hasFunction(*runtime,0x103000u)) {
        auto targetFn = reo_irq_integer::lookupFunction(*runtime,0x103000u);
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        targetFn(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033ACu; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x1033ACu) { return; }
    } else {
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        ReoCpuIrq_103000(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033ACu; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x1033ACu) { return; }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033ACu;
label_1033ac:
    // 0x1033ac: 0x40882d  daddu       $s1, $v0, $zero
    reo_source_entry.at(0x1033acu,0x0040882du);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033acu;
    SET_GPR_U64(ctx, 17, (uint64_t)GPR_U64(ctx, 2) + (uint64_t)GPR_U64(ctx, 0));
    reo_source_entry.at(0x1033b0u,0x0c040bc2u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033B0u;
    SET_GPR_U32(ctx, 31, 0x1033B8u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033B4u;
    REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x1033B0u;
    reo_source_entry.at(0x1033b4u,0x0200202du);
        SET_GPR_U64(ctx, 4, (uint64_t)GPR_U64(ctx, 16) + (uint64_t)GPR_U64(ctx, 0));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x102F08u;
    if (reo_irq_integer::hasFunction(*runtime,0x102F08u)) {
        auto targetFn = reo_irq_integer::lookupFunction(*runtime,0x102F08u);
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        targetFn(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033B8u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x1033B8u) { return; }
    } else {
        const uint32_t __entryPc = REO_SOURCE_READ(ctx,ctx->pc);
        ReoCpuIrq_102f08(rdram, ctx, runtime);
        if (REO_SOURCE_READ(ctx,ctx->pc) == __entryPc) { REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033B8u; }
        if (REO_SOURCE_READ(ctx,ctx->pc) != 0x1033B8u) { return; }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033B8u;
label_1033b8:
    reo_source_entry.at(0x1033b8u,0x3c02ffffu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033b8u;
    SET_GPR_S32(ctx, 2, (int32_t)((uint32_t)65535 << 16));
    reo_source_entry.at(0x1033bcu,0x8e030030u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033bcu;
    SET_GPR_S32(ctx, 3, (int32_t)READ32(ADD32(GPR_U32(ctx, 16), 48)));
    reo_source_entry.at(0x1033c0u,0x3442ffffu);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033c0u;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 2) | (uint64_t)(uint16_t)65535);
    reo_source_entry.at(0x1033c4u,0x54620001u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033C4u;
    {
        const bool branch_taken_0x1033c4 = (GPR_U64(ctx, 3) != GPR_U64(ctx, 2));
        if (branch_taken_0x1033c4) {
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033C8u;
            REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x1033C4u;
    reo_source_entry.at(0x1033c8u,0xae110030u);
        WRITE32(ADD32(GPR_U32(ctx, 16), 48), GPR_U32(ctx, 17));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
            REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033CCu;
            goto label_1033cc;
        }
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033CCu;
label_1033cc:
    reo_source_entry.at(0x1033ccu,0x8e020000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033ccu;
    SET_GPR_S32(ctx, 2, (int32_t)READ32(ADD32(GPR_U32(ctx, 16), 0)));
    reo_source_entry.at(0x1033d0u,0x2403fff3u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033d0u;
    SET_GPR_S32(ctx, 3, (int32_t)ADD32(GPR_U32(ctx, 0), 4294967283));
    reo_source_entry.at(0x1033d4u,0xae000020u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033d4u;
    WRITE32(ADD32(GPR_U32(ctx, 16), 32), GPR_U32(ctx, 0));
    // 0x1033d8: 0x431024  and         $v0, $v0, $v1
    reo_source_entry.at(0x1033d8u,0x00431024u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033d8u;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 2) & GPR_U64(ctx, 3));
    reo_source_entry.at(0x1033dcu,0xdfbf0020u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033dcu;
    SET_GPR_U64(ctx, 31, READ64(ADD32(GPR_U32(ctx, 29), 32)));
    reo_source_entry.at(0x1033e0u,0x34420105u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033e0u;
    SET_GPR_U64(ctx, 2, GPR_U64(ctx, 2) | (uint64_t)(uint16_t)261);
    reo_source_entry.at(0x1033e4u,0xdfb10010u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033e4u;
    SET_GPR_U64(ctx, 17, READ64(ADD32(GPR_U32(ctx, 29), 16)));
    reo_source_entry.at(0x1033e8u,0xae020000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033e8u;
    WRITE32(ADD32(GPR_U32(ctx, 16), 0), GPR_U32(ctx, 2));
    reo_source_entry.at(0x1033ecu,0xdfb00000u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033ecu;
    SET_GPR_U64(ctx, 16, READ64(ADD32(GPR_U32(ctx, 29), 0)));
    reo_source_entry.at(0x1033f0u,0x03e00008u);
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033F0u;
    {
        uint32_t jumpTarget = GPR_U32(ctx, 31);
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033F4u;
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = true; REO_SOURCE_WRITE(rdram,ctx,ctx->branch_pc) = 0x1033F0u;
    reo_source_entry.at(0x1033f4u,0x27bd0030u);
        SET_GPR_S32(ctx, 29, (int32_t)ADD32(GPR_U32(ctx, 29), 48));
        REO_SOURCE_WRITE(rdram,ctx,ctx->in_delay_slot) = false;
        REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = jumpTarget;
        switch (jumpTarget) {
            case 0x1033ACu: goto label_1033ac;
            case 0x1033B8u: goto label_1033b8;
            case 0x1033CCu: goto label_1033cc;
            default: break;
        }
        return;
    }
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = 0x1033F8u;
    REO_SOURCE_WRITE(rdram,ctx,ctx->pc) = GPR_U32(ctx, 31); return;
}

} // namespace reo_irq_integer
