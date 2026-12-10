#pragma once
#include "parent_natural_runtime.h"
#include "parent_first_entry.h"
#include "parent_context_lifecycle.h"
#include "ps2_guest_sched.h"
#include <algorithm>
#include <cstring>
#include <mutex>
#include <vector>

namespace reo_parent_natural {
// A pre-owner entry filter only. This object cannot issue a ColdEntry, Call,
// source permit, scalar role, GPU result, or complete-selection capability.
class BoundedGraphicsEntryFilter final {
    PS2Runtime* runtime_;PS2Runtime::RecompiledFunction body_;
    uint32_t entry_,command_;bool setter_;
public:
    BoundedGraphicsEntryFilter(PS2Runtime& runtime,uint32_t entry,uint32_t command)
      :runtime_(&runtime),body_(runtime.hasFunction(entry)?runtime.lookupFunction(entry):nullptr),entry_(entry),command_(command),setter_(entry==0x196010u){
        if(!body_||(entry!=0x197900u&&entry!=0x196010u)||
           (setter_?command!=0x5au:command!=0u)||runtime.isStopRequested())
            throw std::invalid_argument("Bounded graphics filter requires its actual registered certified original body");
    }
    PS2Runtime* runtime()const noexcept{return runtime_;}
    bool matches(PS2Runtime& runtime,R5900Context& context,uint32_t entry)const {
        if(&runtime!=runtime_||currentRuntime()!=&runtime||currentContext()!=&context||
           !ps2ActualGuestExecutionDepth(&runtime)||ps2_sched::currentThread()<1||context.pc!=entry||runtime.isStopRequested())
            throw std::runtime_error("Bounded first graphics filter lost the actual Runtime.cpu task/scope");
        if(entry!=entry_)return false;
        const auto storage=retainActualGuestContextStorage(runtime,context);
        if(!storage)throw std::runtime_error("Selected native graphics entry has no genuine retained context allocation");
        if(!runtime.hasFunction(entry_)||runtime.lookupFunction(entry_)!=body_)throw std::runtime_error("Bounded first graphics original body changed after factory registration");
        uint32_t command=0;if(setter_)std::memcpy(&command,&context.r[4],4u);
        return !setter_||command==command_;
    }
};
namespace bounded_entry_filter_detail {
inline std::mutex mutex;
inline std::vector<std::weak_ptr<const BoundedGraphicsEntryFilter>> filters;
}
inline std::shared_ptr<const BoundedGraphicsEntryFilter> retainBoundedGraphicsEntryFilter(PS2Runtime& runtime,uint32_t entry,uint32_t command){
    auto filter=std::make_shared<const BoundedGraphicsEntryFilter>(runtime,entry,command);
    std::lock_guard<std::mutex> lock(bounded_entry_filter_detail::mutex);
    auto& filters=bounded_entry_filter_detail::filters;
    filters.erase(std::remove_if(filters.begin(),filters.end(),[](const auto& weak){return weak.expired();}),filters.end());
    for(const auto& weak:filters)if(auto existing=weak.lock())if(existing->runtime()==&runtime)
        throw std::logic_error("Actual Runtime already has a retained bounded first graphics selector");
    filters.push_back(filter);return filter;
}
inline bool boundedGraphicsFirstEntryMatches(PS2Runtime& runtime,R5900Context& context,uint32_t entry){
    std::shared_ptr<const BoundedGraphicsEntryFilter> selected;
    {std::lock_guard<std::mutex> lock(bounded_entry_filter_detail::mutex);
     for(const auto& weak:bounded_entry_filter_detail::filters)if(auto filter=weak.lock())if(filter->runtime()==&runtime)selected=std::move(filter);}
    return !selected||selected->matches(runtime,context,entry);
}
}
