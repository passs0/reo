#pragma once
#include "parent_natural_runtime.h"
#include "parent_first_entry.h"
#include "pre_entry_control_journal.h"
#include "tools/parallel_gs_backend/resident_geometry/explicit_source_write.hpp"
#include "ps2_guest_sched.h"
#include <thread>

void sub_001A0D10_0x1a0d10(uint8_t*,R5900Context*,PS2Runtime*);
void sub_001A0DA0_0x1a0da0(uint8_t*,R5900Context*,PS2Runtime*);
void sub_001A5B10_0x1a5b10(uint8_t*,R5900Context*,PS2Runtime*);
void sub_001A0F70_0x1a0f70(uint8_t*,R5900Context*,PS2Runtime*);
void sub_001A1370_0x1a1370(uint8_t*,R5900Context*,PS2Runtime*);
void sub_001A0E10_0x1a0e10(uint8_t*,R5900Context*,PS2Runtime*);
void sub_001A1270_0x1a1270(uint8_t*,R5900Context*,PS2Runtime*);
void sub_001A13F0_0x1a13f0(uint8_t*,R5900Context*,PS2Runtime*);
void sub_001A5B40_0x1a5b40(uint8_t*,R5900Context*,PS2Runtime*);
void sub_001A1600_0x1a1600(uint8_t*,R5900Context*,PS2Runtime*);
namespace reo_parent_natural {
class PoolControlWriterCatalogue;
class PoolWriterScope;
inline thread_local const PoolWriterScope* actualPoolWriterScope=nullptr;
// Only the eight exact generated bodies can construct this stack capability.
// Actual source store hooks remain the ordinary matched write transaction.
class PoolWriterScope final {
    friend class PoolControlWriterCatalogue;
    friend void ::sub_001A0D10_0x1a0d10(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ::sub_001A0DA0_0x1a0da0(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ::sub_001A5B10_0x1a5b10(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ::sub_001A0F70_0x1a0f70(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ::sub_001A1370_0x1a1370(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ::sub_001A0E10_0x1a0e10(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ::sub_001A1270_0x1a1270(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ::sub_001A13F0_0x1a13f0(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ::sub_001A1600_0x1a1600(uint8_t*,R5900Context*,PS2Runtime*);
    AccessScope actualSourceScope_;
    PreEntryIntegerSourceHandle priorPreEntry_,preEntry_;
    std::shared_ptr<PreEntryIntegerSourceLife> preEntryLife_;
    const PoolWriterScope* parent_;uint8_t* ram_;R5900Context* context_;PS2Runtime* runtime_;
    uint32_t registryEntry_;PS2Runtime::RecompiledFunction body_;std::thread::id thread_;
    PoolWriterScope(uint8_t* ram,R5900Context* context,PS2Runtime* runtime,uint32_t entry,PS2Runtime::RecompiledFunction body)
      :actualSourceScope_(runtime,context),priorPreEntry_(actualPreEntryIntegerSource),parent_(actualPoolWriterScope),ram_(ram),context_(context),runtime_(runtime),registryEntry_(entry),body_(body),thread_(std::this_thread::get_id()){
        // Collection precedes graphics enrollment; ordinary execution keeps
        // only the existing private original-body scope.
        if(actualFirstEntryEnrollmentRequested()){
            preEntryLife_=std::make_shared<PreEntryIntegerSourceLife>();
            preEntry_=PreEntryIntegerSourceHandle(new PreEntryIntegerSource(PreEntryIntegerSource::Kind::Pool,runtime,context,entry,body,preEntryLife_,
                [this]{requireActualSource(ram_,*context_,*runtime_);if(registryEntry_==0x1a0da0u&&parent_&&(parent_->context_!=context_||parent_->runtime_!=runtime_))throw std::invalid_argument("Pool initializer crossed its real caller context");},
                parent_?parent_->registryEntry_:0u,parent_?parent_->body_:nullptr));
        }
        actualPoolWriterScope=this;if(preEntry_)actualPreEntryIntegerSource=preEntry_;
    }
    void requireActualSource(uint8_t* ram,R5900Context& context,PS2Runtime& runtime)const {
        if(actualPoolWriterScope!=this||ram_!=ram||context_!=&context||runtime_!=&runtime||thread_!=std::this_thread::get_id()||
          currentRuntime()!=&runtime||currentContext()!=&context||!ps2ActualGuestExecutionDepth(&runtime)||runtime.isStopRequested()||
          !runtime.hasFunction(registryEntry_)||runtime.lookupFunction(registryEntry_)!=body_)
            throw std::invalid_argument("Pool writer lacks authentic generated body/Runtime/guest scope");
    }
public:
    PoolWriterScope(const PoolWriterScope&)=delete;
    ~PoolWriterScope(){if(preEntryLife_)preEntryLife_->active.store(false,std::memory_order_release);actualPreEntryIntegerSource=priorPreEntry_;actualPoolWriterScope=parent_;}
};
inline constexpr bool ActualPoolWriterCatalogueInstalled=false;
}
