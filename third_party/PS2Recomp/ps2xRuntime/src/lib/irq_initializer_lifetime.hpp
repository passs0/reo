#pragma once
#include "parent_context_lifecycle.h"
#include <array>
#include <cstring>
namespace ps2_syscalls {void dispatchDmacHandlersForCause(uint8_t*,PS2Runtime*,uint32_t);}
namespace reo_parent_natural {
class IrqInitializer final {
    friend void ps2_syscalls::dispatchDmacHandlersForCause(uint8_t*,PS2Runtime*,uint32_t);
    PS2Runtime* runtime_;uint8_t* ram_;int32_t task_;std::thread::id hostThread_;
    uint32_t registration_,handler_,cause_,gp_,argument_,stackTop_;
    PS2Runtime::RecompiledFunction originalStep_;
    std::shared_ptr<GuestContextStorage> storage_;std::array<uint8_t,sizeof(R5900Context)> initialImage_{};
    IrqInitializer(PS2Runtime& runtime,uint8_t* ram,uint32_t registration,uint32_t handler,uint32_t cause,
        uint32_t gp,uint32_t argument,uint32_t stackTop)
      :runtime_(&runtime),ram_(ram),task_(ps2_sched::currentThread()),hostThread_(std::this_thread::get_id()),
       registration_(registration),handler_(handler),cause_(cause),gp_(gp),argument_(argument),stackTop_(stackTop),originalStep_(runtime.lookupFunction(handler)){
        if(!ram||ram!=runtime.memory().getRDRAM()||!registration||!handler||!originalStep_||!stackTop||task_<0||runtime.isStopRequested())throw std::invalid_argument("IRQ initializer lacks actual registered source/runtime/stack");
        storage_=std::shared_ptr<GuestContextStorage>(new GuestContextStorage(runtime,task_,this));
        auto* ctx=storage_->get();
        // Exactly the original dispatch initializer. This is a fresh literal
        // Context/control image; no parent's numerical lane is copied.
        ctx->r[28]=_mm_set_epi64x(0,int64_t(int32_t(gp_)));ctx->r[29]=_mm_set_epi64x(0,int64_t(int32_t(stackTop_)));ctx->r[31]=_mm_set_epi64x(0,0);
        ctx->r[4]=_mm_set_epi64x(0,int64_t(int32_t(cause_)));ctx->r[5]=_mm_set_epi64x(0,int64_t(int32_t(argument_)));ctx->r[6]=_mm_set_epi64x(0,0);ctx->r[7]=_mm_set_epi64x(0,0);ctx->pc=handler_;
        std::memcpy(initialImage_.data(),ctx,sizeof(R5900Context));
    }
public:
    IrqInitializer(const IrqInitializer&)=delete;
    PS2Runtime& runtime()const noexcept{return *runtime_;}
    R5900Context& context()const noexcept{return *storage_->get();}
    const std::shared_ptr<GuestContextStorage>& storage()const noexcept{return storage_;}
    uint32_t handler()const noexcept{return handler_;}uint32_t cause()const noexcept{return cause_;}
    uint32_t gp()const noexcept{return gp_;}uint32_t argument()const noexcept{return argument_;}uint32_t stackTop()const noexcept{return stackTop_;}
    uint32_t registration()const noexcept{return registration_;}int32_t task()const noexcept{return task_;}
    PS2Runtime::RecompiledFunction sourceStep()const noexcept{return originalStep_;}
    const std::array<uint8_t,sizeof(R5900Context)>& certifiedInitialImage()const noexcept{return initialImage_;}
    void validateBeforeAnyIrqInstructionOnEe()const {validateActualSourceOnEe();if(std::memcmp(initialImage_.data(),storage_->get(),sizeof(R5900Context)))throw std::invalid_argument("IRQ fresh initializer was changed before its first source instruction");}
    void validateActualSourceOnEe()const {
        if(currentRuntime()!=runtime_||currentContext()!=storage_->get()||!ps2ActualGuestExecutionDepth(runtime_)||ps2_sched::currentThread()!=task_||hostThread_!=std::this_thread::get_id()||runtime_->isStopRequested()||runtime_->lookupFunction(handler_)!=originalStep_)
            throw std::invalid_argument("IRQ source event lost actual guest/context/thread/registered function identity");
    }
};
using IrqInitializerHandle=std::shared_ptr<const IrqInitializer>;
inline constexpr bool ActualIrqInitializerRegistrationInstalled=false;
}
