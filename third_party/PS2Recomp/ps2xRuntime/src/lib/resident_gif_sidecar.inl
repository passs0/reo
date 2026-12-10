// Include in ps2_gif_arbiter.cpp after its existing namespace helper block.
#include "resident_gif_sidecar.h"
#include <mutex>
#include <unordered_map>
#include <stdexcept>
namespace reo_resident_live {
namespace {
using RawPacket=std::function<void(const uint8_t*,uint32_t)>;
struct TypedEffect {uint64_t ordinal;GifPathId path;bool image;std::function<void(const RawPacket&)> callback;};
struct ArbiterSidecar {uint64_t nextOrdinal=1;uint32_t owners=1;const void* singleOrdinary=nullptr;uint64_t singleOrdinal=0;std::unordered_map<const void*,uint64_t> ordinary;std::vector<TypedEffect> effects;};
std::mutex sidecarMutex;
std::unordered_map<GifArbiter*,ArbiterSidecar> sidecars;
std::atomic<uint32_t> sidecarCount{0};
}
void armArbiter(GifArbiter& arbiter) {
    std::lock_guard<std::mutex> lock(sidecarMutex);
    auto inserted=sidecars.emplace(&arbiter,ArbiterSidecar{});
    if(!inserted.second)++inserted.first->second.owners;
    sidecarCount.store(uint32_t(sidecars.size()),std::memory_order_release);
}
void disarmArbiter(GifArbiter& arbiter)noexcept {
    std::lock_guard<std::mutex> lock(sidecarMutex);auto found=sidecars.find(&arbiter);
    if(found!=sidecars.end()&&!--found->second.owners)sidecars.erase(found);
    sidecarCount.store(uint32_t(sidecars.size()),std::memory_order_release);
}
void submitResidentPath1(GifArbiter& arbiter,std::function<void()> callback) {
    if(!callback)throw std::invalid_argument("Null resident PATH1 effect");
    std::lock_guard<std::mutex> lock(sidecarMutex);
    const auto found=sidecars.find(&arbiter);
    if(found==sidecars.end())throw std::logic_error("Resident arbiter was not armed before submission");
    auto& state=found->second;
    if(state.effects.size()==4096)throw std::overflow_error("Resident arbitration prefix full");
    state.effects.push_back({state.nextOrdinal++,GifPathId::Path1,false,
        [callback=std::move(callback)](const RawPacket&){callback();}});
}
void submitMoviePath3(GifArbiter& arbiter,bool image,std::function<void(const RawPacket&)> callback) {
    if(!callback)throw std::invalid_argument("Null movie PATH3 operation");
    std::lock_guard<std::mutex> lock(sidecarMutex);auto found=sidecars.find(&arbiter);
    if(found==sidecars.end())throw std::logic_error("Movie arbiter was not armed before ordinary submissions");
    auto& state=found->second;
    if(state.effects.size()==4096)throw std::overflow_error("Movie arbitration prefix full");
    state.effects.push_back({state.nextOrdinal++,GifPathId::Path3,image,std::move(callback)});
}
void noteOrdinary(GifArbiter& arbiter,const GifArbiterPacket& packet) {
    if(!sidecarCount.load(std::memory_order_acquire))return;
    std::lock_guard<std::mutex> lock(sidecarMutex);const auto found=sidecars.find(&arbiter);
    if(found==sidecars.end())return;
    auto& state=found->second;
    // vector moves/reallocation/stable_sort retain the raw byte allocation.
    // No opaque bytes or forged GIF tags are inserted into the actual queue.
    if(packet.data.empty() || packet.data.data()==state.singleOrdinary)
        throw std::logic_error("Resident raw packet allocation identity collision");
    // XGKICK usually submits and drains exactly one ordinary packet. Keep its
    // provenance inline instead of allocating a hash node for every kick.
    if(!state.singleOrdinary&&state.ordinary.empty()){
        state.singleOrdinary=packet.data.data();state.singleOrdinal=state.nextOrdinal++;return;
    }
    if(!state.ordinary.emplace(packet.data.data(),state.nextOrdinal++).second)
        throw std::logic_error("Resident raw packet allocation identity collision");
}
bool drainSidecar(GifArbiter& arbiter,std::vector<GifArbiterPacket>& packets,
                  const std::function<void(const uint8_t*,uint32_t)>& raw) {
    if(!sidecarCount.load(std::memory_order_acquire))return false;
    ArbiterSidecar prefix;bool single=false;
    {
        std::lock_guard<std::mutex> lock(sidecarMutex);const auto found=sidecars.find(&arbiter);
        if(found==sidecars.end())return false;
        auto& state=found->second;
        single=packets.size()==1&&state.effects.empty()&&state.ordinary.empty()&&
            state.singleOrdinary==packets.front().data.data()&&!packets.front().data.empty();
        prefix.singleOrdinary=state.singleOrdinary;prefix.singleOrdinal=state.singleOrdinal;
        state.singleOrdinary=nullptr;state.singleOrdinal=0;
        prefix.ordinary=std::move(state.ordinary);prefix.effects=std::move(state.effects);
    }
    if(single){
        // No competing paths/effects exist, so priority and ordinal sorting are
        // identities. Preserve the same callback, path, and exception cleanup.
        try{gs_backend_bridge::PathScope scope(uint8_t(packets.front().pathId));
            raw(packets.front().data.data(),uint32_t(packets.front().data.size()));}
        catch(...){packets.clear();disarmArbiter(arbiter);throw;}
        packets.clear();return true;
    }
    struct Dispatch {
        uint64_t ordinal=0;GifPathId path=GifPathId::Path1;
        bool directHl=false,path3Image=false;
        GifArbiterPacket* packet=nullptr;std::function<void(const RawPacket&)> effect;
    };
    std::vector<Dispatch> ordered;ordered.reserve(packets.size()+prefix.effects.size());
    for(auto& packet:packets) {
        const auto found=prefix.ordinary.find(packet.data.data());
        if(found==prefix.ordinary.end()&&packet.data.data()!=prefix.singleOrdinary) {
            disarmArbiter(arbiter);packets.clear();
            throw std::logic_error("Arbiter armed after an ordinary queued packet; sequence provenance unavailable");
        }
        const uint64_t ordinal=packet.data.data()==prefix.singleOrdinary?prefix.singleOrdinal:found->second;
        ordered.push_back({ordinal,packet.pathId,packet.path2DirectHl,packet.path3Image,&packet,{}});
    }
    for(auto& effect:prefix.effects)ordered.push_back({effect.ordinal,effect.path,false,effect.image,nullptr,std::move(effect.callback)});
    std::sort(ordered.begin(),ordered.end(),[](const Dispatch& a,const Dispatch& b){return a.ordinal<b.ordinal;});
    std::stable_sort(ordered.begin(),ordered.end(),[](const Dispatch& a,const Dispatch& b){
        // Mechanically identical priority/exception ordering to original drain.
        if(a.directHl!=b.directHl || a.path3Image!=b.path3Image) {
            if(a.path3Image&&b.directHl)return true;
            if(a.directHl&&b.path3Image)return false;
        }
        return uint8_t(a.path)<uint8_t(b.path);
    });
    try {
        for(auto& entry:ordered) {
            gs_backend_bridge::PathScope scope(uint8_t(entry.path));
            if(entry.effect)entry.effect(raw);
            else if(entry.packet && !entry.packet->data.empty())
                raw(entry.packet->data.data(),uint32_t(entry.packet->data.size()));
        }
    } catch(...) {
        // No stale allocation identities/callbacks survive exception or retry.
        packets.clear();disarmArbiter(arbiter);throw;
    }
    packets.clear();return true;
}
} // namespace reo_resident_live
