#pragma once
// Private read-only source sidecar. No public runtime ABI/header changes.
#include <algorithm>
#include <cstdint>
#include <functional>
#include <mutex>
#include <vector>
#include <unordered_map>
namespace reo_palette_origin {
struct Span {uint32_t offset=0,address=0,bytes=0;uint64_t allocation=0;bool scratch=false;};
using Spans=std::vector<Span>;
struct Callbacks {
    std::function<uint64_t(const void*,uint32_t,uint32_t,bool)> allocation;
    std::function<void(const void*,uint32_t,uint32_t,const uint8_t*,uint32_t,const Spans&)> unpack;
};
inline std::mutex mutex;
inline Callbacks callbacks;
struct Frozen {const void* memory=nullptr;uint32_t bytes=0;Spans spans;};
inline std::unordered_map<const uint8_t*,Frozen> frozen;
inline bool enabled(){return bool(callbacks.allocation)&&bool(callbacks.unpack);}
inline void install(Callbacks value){std::lock_guard<std::mutex> l(mutex);callbacks=std::move(value);frozen.clear();}
inline Spans slice(const Spans& source,uint32_t at,uint32_t bytes){Spans result;const uint64_t end=uint64_t(at)+bytes;
    for(const auto& s:source){const uint64_t begin=s.offset,finish=begin+s.bytes;if(finish<=at||begin>=end)continue;
        const uint64_t low=std::max<uint64_t>(at,begin),high=std::min<uint64_t>(end,finish);
        result.push_back({uint32_t(low-at),s.address+uint32_t(low-begin),uint32_t(high-low),s.allocation,s.scratch});}
    return result;
}
inline Spans concatenate(const Spans& a,uint32_t firstBytes,const Spans& b){Spans out=a;
    if(out.size()+b.size()>32768)return {};for(auto s:b){if(uint64_t(s.offset)+firstBytes>0xffffffffu)return {};s.offset+=firstBytes;out.push_back(s);}return out;
}
inline void append(Spans& spans,const void* memory,uint32_t offset,uint32_t address,uint32_t bytes,bool scratch)noexcept{
    try{if(!enabled()||!bytes||spans.size()>=32768)return;const uint64_t id=callbacks.allocation(memory,address,bytes,scratch);spans.push_back({offset,address,bytes,id,scratch});}catch(...){}
}
inline void bind(const void* memory,const uint8_t* copied,uint32_t bytes,Spans spans)noexcept{
    try{if(!enabled()||!copied||!bytes)return;std::lock_guard<std::mutex> l(mutex);if(frozen.size()>=128)frozen.clear();frozen[copied]={memory,bytes,std::move(spans)};}catch(...){}
}
inline Spans begin(const void* memory,const uint8_t* data,uint32_t bytes,const uint8_t* ram,const uint8_t* spr)noexcept{
    try{if(!enabled())return {};{std::lock_guard<std::mutex> l(mutex);const auto it=frozen.find(data);if(it!=frozen.end()){auto copy=std::move(it->second);frozen.erase(it);if(copy.memory==memory&&copy.bytes==bytes)return std::move(copy.spans);return {};}}
        const uintptr_t source=reinterpret_cast<uintptr_t>(data),main=reinterpret_cast<uintptr_t>(ram),scratch=reinterpret_cast<uintptr_t>(spr);Spans out;
        if(ram&&source>=main&&source-main<0x2000000u&&bytes<=0x2000000u-(source-main))append(out,memory,0,uint32_t(source-main),bytes,false);
        else if(spr&&source>=scratch&&source-scratch<16384u&&bytes<=16384u-(source-scratch))append(out,memory,0,uint32_t(source-scratch),bytes,true);
        return out;
    }catch(...){return {};}
}
inline void complete(const void* memory,uint32_t command,uint32_t tops,const uint8_t* raw,uint32_t bytes,const Spans& origins,uint32_t at)noexcept{
    try{if(enabled())callbacks.unpack(memory,command,tops,raw,bytes,slice(origins,at,bytes));}catch(...){}
}
}
