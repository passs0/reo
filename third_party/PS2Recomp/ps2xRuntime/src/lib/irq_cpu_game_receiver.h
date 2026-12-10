#pragma once
#include "irq_initializer_lifetime.hpp"
namespace reo_irq_integer {
// Defined only by the actual File1 GAME translation unit. No Runtime symbol
// references a generated GAME body or the private integer implementation.
void installActualOriginalCpuIrqGameReceiver(PS2Runtime&);
class OriginalCpuIrqGameReceiver final {
    friend void installActualOriginalCpuIrqGameReceiver(PS2Runtime&);
    friend void registerActualOriginalCpuIrqGameReceiver(PS2Runtime&,std::shared_ptr<const OriginalCpuIrqGameReceiver>);
    using Receive=void(*)(const reo_parent_natural::IrqInitializerHandle&,const std::shared_ptr<reo_parent_natural::ControlTarget>&);
    PS2Runtime* runtime_;
    std::weak_ptr<reo_parent_natural::context_lifecycle_detail::Storage> lifetime_;
    PS2Runtime::RecompiledFunction original_;
    Receive receive_;
    OriginalCpuIrqGameReceiver(PS2Runtime&,PS2Runtime::RecompiledFunction,Receive);
public:
    OriginalCpuIrqGameReceiver(const OriginalCpuIrqGameReceiver&)=delete;
    void requireRuntime(PS2Runtime&,uint32_t)const;
    void receive(const reo_parent_natural::IrqInitializerHandle&,const std::shared_ptr<reo_parent_natural::ControlTarget>&)const;
};
using OriginalCpuIrqGameReceiverHandle=std::shared_ptr<const OriginalCpuIrqGameReceiver>;
void registerActualOriginalCpuIrqGameReceiver(PS2Runtime&,OriginalCpuIrqGameReceiverHandle);
void requireRegisteredOriginalCpuIrqGameReceiver(PS2Runtime&,uint32_t);
void runRegisteredOriginalCpuIrq(const reo_parent_natural::IrqInitializerHandle&,const std::shared_ptr<reo_parent_natural::ControlTarget>&);
}
