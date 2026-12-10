// Included by ps2_memory.cpp; no public Runtime/Memory/GifArbiter layout change.
#include "native_movie_image.h"
#include "native_movie_batch.h"
#include "resident_gif_sidecar.h"
#include "gs_priv_atomic.h"
#include "ps2_runtime.h"
#include <map>
namespace reo_native_movie {
void publishWithActualIoLock(const std::function<void()>&);
namespace {
using Dispatch=std::function<void(GifArbiter&)>;
struct Binding {
    PS2Runtime* runtime=nullptr;GifArbiter* arbiter=nullptr;Lookup lookup=nullptr;
    uint64_t nextSourceEvent=0,submissions=0,epoch=0;std::atomic<bool> activeDma{false};
    std::map<const void*,Dispatch> chains;
    std::function<void()> pendingPublication;
};
std::mutex imageBindingsMutex;
std::map<PS2Memory*,std::shared_ptr<Binding>> imageBindings;
std::shared_ptr<Binding> imageBinding(PS2Memory& memory) {
    std::lock_guard<std::mutex> lock(imageBindingsMutex);
    auto found=imageBindings.find(&memory);return found==imageBindings.end()?nullptr:found->second;
}
std::shared_ptr<PreparedImage> prepare(PS2Memory& memory,uint32_t source,uint32_t bytes) {
    auto binding=imageBinding(memory);if(!binding||!binding->lookup)return {};
    std::shared_ptr<PreparedImage> image;
    const auto ownership=binding->lookup(*binding->runtime,++binding->nextSourceEvent,source,bytes,image);
    if(ownership==Ownership::Unowned) {if(image)throw std::logic_error("Unowned movie source returned an image");return {};}
    if(ownership!=Ownership::Owned||!image||image->bytes()!=bytes||!image->epoch()||image->epoch()!=gsPrivCurrentEpoch())
        throw std::runtime_error("Original GIF source touches a stale or invalid GPU movie output");
    return image;
}
void noteSubmitted(const std::shared_ptr<Binding>& binding,uint64_t epoch) {
    if(!binding||!binding->arbiter||!epoch)throw std::logic_error("Movie source has no actual arbiter binding");
    if(binding->activeDma)throw std::runtime_error("Original GIF DMA restarted before its real movie consumer fence");
    binding->epoch=epoch;binding->activeDma=true;++binding->submissions;
}
}
void bindImageArbiter(PS2Runtime& runtime,PS2Memory& memory,GifArbiter& arbiter) {
    const char* enabled=std::getenv("REO_GPU_MOVIE");if(!enabled||std::atoi(enabled)==0)return;
    std::lock_guard<std::mutex> lock(imageBindingsMutex);
    auto& binding=imageBindings[&memory];if(!binding)binding=std::make_shared<Binding>();
    if(binding->runtime&&binding->runtime!=&runtime)throw std::logic_error("Movie arbiter belongs to a different Runtime");
    if(binding->arbiter==&arbiter)return;
    if(binding->arbiter)throw std::runtime_error("Movie arbiter replaced before a real joined teardown");
    reo_resident_live::armArbiter(arbiter);binding->runtime=&runtime;binding->arbiter=&arbiter;
}
void installImageProvider(PS2Runtime& runtime,Lookup lookup) {
    if(!lookup)throw std::invalid_argument("Missing original movie IMAGE source provider");
    std::lock_guard<std::mutex> lock(imageBindingsMutex);
    auto& binding=imageBindings[&runtime.memory()];if(!binding)binding=std::make_shared<Binding>();
    if(binding->lookup||binding->runtime&&binding->runtime!=&runtime)throw std::logic_error("Original movie source provider already installed");
    binding->runtime=&runtime;binding->lookup=lookup;
}
void releaseImageProviderAfterGsJoin(PS2Runtime& runtime)noexcept {
    std::lock_guard<std::mutex> lock(imageBindingsMutex);auto found=imageBindings.find(&runtime.memory());
    if(found==imageBindings.end())return;
    if(found->second->arbiter)reo_resident_live::disarmArbiter(*found->second->arbiter);
    imageBindings.erase(found);
}
void Chain::flush(const std::vector<uint8_t>& bytes) {
    if(bytes.size()>ordinaryBegin_)pieces_.push_back({{bytes.begin()+ordinaryBegin_,bytes.end()},nullptr});
    ordinaryBegin_=bytes.size();
}
bool Chain::append(PS2Memory& memory,uint32_t source,uint32_t bytes,bool scratch,const std::vector<uint8_t>& controls) {
    if(scratch)return false;
    auto image=prepare(memory,source,bytes);if(!image)return false;
    flush(controls);pieces_.push_back({{},std::move(image)});return true;
}
void Chain::bind(PS2Memory& memory,std::vector<uint8_t>& controls) {
    if(!hasImages())return;flush(controls);if(controls.empty())controls.reserve(1);
    auto binding=imageBinding(memory);uint64_t epoch=0;
    for(const auto& piece:pieces_)if(piece.image){if(epoch&&epoch!=piece.image->epoch())throw std::runtime_error("One original GIF chain crosses movie epochs");epoch=piece.image->epoch();}
    bool beginsImage=!pieces_.empty()&&bool(pieces_.front().image);
    if(!pieces_.empty()&&pieces_.front().control.size()>=16) {
        uint64_t tag=0;std::memcpy(&tag,pieces_.front().control.data(),8);
        beginsImage=((tag>>58u)&3u)==2u;
    }
    auto pieces=std::make_shared<std::vector<Piece>>(std::move(pieces_));
    if(!binding||!binding->chains.emplace(controls.data(),[pieces,beginsImage,binding,epoch](GifArbiter& arbiter){
        noteSubmitted(binding,epoch);
        reo_resident_live::submitMoviePath3(arbiter,beginsImage,[pieces](const std::function<void(const uint8_t*,uint32_t)>& raw){
            if(batchableTransferChain(*pieces)){queueImageBatch(pieces);return;}
            for(const auto& piece:*pieces) {
                if(piece.image)queueImage(piece.image);
                else if(!piece.control.empty())raw(piece.control.data(),uint32_t(piece.control.size()));
            }
        });
    }).second)throw std::logic_error("Duplicate original movie chain allocation identity");
}
bool submitChain(PS2Memory& memory,const uint8_t* identity) {
    auto binding=imageBinding(memory);if(!binding)return false;
    auto found=binding->chains.find(identity);if(found==binding->chains.end())return false;
    auto dispatch=std::move(found->second);binding->chains.erase(found);dispatch(*binding->arbiter);return true;
}
bool submitDirect(PS2Memory& memory,uint32_t source,uint32_t bytes,bool masked) {
    auto image=prepare(memory,source,bytes);if(!image)return false;
    if(masked)throw std::runtime_error("Owned movie IMAGE cannot lose source identity in masked PATH3 storage");
    auto binding=imageBinding(memory);noteSubmitted(binding,image->epoch());
    reo_resident_live::submitMoviePath3(*binding->arbiter,true,[image](const std::function<void(const uint8_t*,uint32_t)>&){queueImage(image);});return true;
}
uint64_t submitted(PS2Memory& memory)noexcept {auto binding=imageBinding(memory);return binding?binding->submissions:0;}
bool ownsDma(PS2Memory& memory)noexcept {auto binding=imageBinding(memory);return binding&&binding->activeDma;}
void queueDmaPublication(PS2Memory& memory,std::function<void()> publication,bool finalTag) {
    auto binding=imageBinding(memory);if(!binding||!binding->activeDma||!publication)throw std::logic_error("No original movie DMA publication owner");
    if(!finalTag) {
        if(binding->pendingPublication)throw std::logic_error("Original movie DMA has duplicate completion publication");
        binding->pendingPublication=std::move(publication);return;
    }
    // std::exchange: a moved-from std::function is not guaranteed empty (libc++ keeps small
    // callables), and a leftover would be reported as a duplicate on the next movie DMA.
    auto channels=std::exchange(binding->pendingPublication,nullptr);
    if(!channels)throw std::logic_error("Original movie DMA final tag preceded its channel publication");
    queuePublication(binding->epoch,[binding,channels=std::move(channels),publication=std::move(publication)]{
        publishWithActualIoLock([&]{channels();publication();binding->activeDma=false;});
    });
}
void rethrowOwnedAccessFailure(PS2Runtime& runtime,uint32_t address) {
    const uint32_t physical=address&0x1fffffffu;
    if(physical<0x1000a000u||physical>=0x1000a100u)return;
    auto binding=imageBinding(runtime.memory());if(!binding||!binding->lookup)return;
    runtime.requestStop();throw;
}
}
