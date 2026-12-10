#include "irq_cpu_game_receiver.h"
#include "source_instruction_access.hpp"
#include "irq_cpu_control.h"
#include "ps2_recompiled_functions.h"
extern PS2Runtime::RecompiledFunction reoActualIrqIntegerRet0Identity()noexcept;
extern PS2Runtime::RecompiledFunction reoActualPoolResolverPassthroughIdentity()noexcept;
namespace reo_irq_integer {
namespace {
struct Original {uint32_t entry;PS2Runtime::RecompiledFunction body;};
const Original originals[]{
{0x18d160u,&::sub_0018D160_0x18d160},{0x18dca0u,&::sub_0018DCA0_0x18dca0},
{0x1a0d70u,&::sub_001A0D70_0x1a0d70},{0x1a1330u,&::sub_001A1330_0x1a1330},
{0x103390u,&::sub_00103390_0x103390},{0x103000u,&::sub_00103000_0x103000},
{0x102f08u,&::sub_00102F08_0x102f08},{0x1036a0u,&::sub_001036A0_0x1036a0},
{0x11d660u,&::sub_0011D660_0x11d660},{0x11d6b8u,&::sub_0011D6B8_0x11d6b8},
{0x1152a0u,&::sub_001152A0_0x1152a0},{0x1143c0u,&::sub_001143C0_0x1143c0}};
void validateOriginals(PS2Runtime& runtime){
    for(const auto& original:originals){const auto registered=runtime.lookupFunction(original.entry);
        const bool ret0=original.entry==0x1036a0u&&registered&&registered==reoActualIrqIntegerRet0Identity();
        const bool pool=original.entry==0x18dca0u&&registered&&registered==reoActualPoolResolverPassthroughIdentity();
        if(registered!=original.body&&!ret0&&!pool)throw std::invalid_argument("GAME IRQ registration differs from actual unchanged original/helper identity");
    }
    // Natural mode keeps the original diagnostic formatter. Registration must
    // validate that identity without claiming it is the SDK ret0 implementation.
    // If an IRQ actually reaches that unlowered formatter, lookupFunction still
    // refuses it before executing an instruction in the owned Context.
    const auto diagnostic=runtime.lookupFunction(0x116848u);
    const auto ret0=reoActualIrqIntegerRet0Identity();
    if(diagnostic!=&::sub_00116848_0x116848&&!(ret0&&diagnostic==ret0))
        throw std::invalid_argument("GAME IRQ diagnostic registration differs from original or reviewed SDK identity");
}
void receiveOriginal(const reo_parent_natural::IrqInitializerHandle& initializer,const std::shared_ptr<reo_parent_natural::ControlTarget>& owner){
    using namespace reo_parent_natural;auto& runtime=initializer->runtime();auto& child=initializer->context();
    validateOriginals(runtime);initializer->validateBeforeAnyIrqInstructionOnEe();
    auto* cpu=dynamic_cast<IrqCpuControlTarget*>(owner.get());auto* exact=dynamic_cast<ExplicitSourceWriteTarget*>(owner.get());
    if(!cpu||!exact)throw OwnedSourceFailure("Registered original IRQ lacks the exact genuine owner receivers");
    auto frame=cpu->enterOriginalCpuIrqContext(initializer);
    Invocation invocation{cpu->beginOriginalCpuIrqControl(initializer),owner,cpu,exact};
    runOriginalCpuIrq(invocation,runtime.memory().getRDRAM(),runtime,child);
    cpu->endOriginalCpuIrqControl(invocation.lease);frame->closeAfterActualCallbackReturn();
    validateOriginals(runtime);
}
}
void installActualOriginalCpuIrqGameReceiver(PS2Runtime& runtime){
    validateOriginals(runtime);
    auto receiver=std::shared_ptr<const OriginalCpuIrqGameReceiver>(new OriginalCpuIrqGameReceiver(runtime,&::sub_0018D160_0x18d160,&receiveOriginal));
    registerActualOriginalCpuIrqGameReceiver(runtime,std::move(receiver));
}
}
