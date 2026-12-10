#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>
#include <stdexcept>
class PS2Runtime;
class PS2Memory;
class GifArbiter;
namespace reo_movie_owner { class Target; }
namespace reo_native_movie {
enum class Ownership { Unowned,Owned,Stale };
class PreparedImage {
public:
    virtual ~PreparedImage()=default;
    virtual uint64_t epoch()const noexcept=0;
    virtual uint32_t bytes()const noexcept=0;
    // Actual GS worker only; must wait the real fragment consumer fence.
    virtual void consume(reo_movie_owner::Target&)=0;
    // Batch support is optional and restricted to one source-qualified picture
    // in one actual GS FIFO closure. Legacy strict consumption remains valid.
    virtual bool canBatchWith(const PreparedImage&)const noexcept{return false;}
    virtual size_t retainedBytes()const noexcept{return sizeof(PreparedImage);}
    virtual void beginBatch(reo_movie_owner::Target&){throw std::logic_error("Movie IMAGE has no GPU batch support");}
    virtual void consumeBatched(reo_movie_owner::Target&){throw std::logic_error("Movie IMAGE has no GPU batch recorder");}
    virtual void endBatch(reo_movie_owner::Target&){throw std::logic_error("Movie IMAGE has no GPU batch completion");}

};
// sourceEvent is the monotonic actual GIF source-fragment receipt, not a
// fabricated PS2 hardware DMA counter. Runtime owns DMA completion separately.
using Lookup=Ownership(*)(PS2Runtime&,uint64_t sourceEvent,uint32_t source,uint32_t bytes,std::shared_ptr<PreparedImage>&);
void installImageProvider(PS2Runtime&,Lookup);
void bindImageArbiter(PS2Runtime&,PS2Memory&,GifArbiter&);
void releaseImageProviderAfterGsJoin(PS2Runtime&)noexcept;
struct ImageChainPiece {std::vector<uint8_t> control;std::shared_ptr<PreparedImage> image;};
class Chain {
    using Piece=ImageChainPiece;
    std::vector<Piece> pieces_;
    size_t ordinaryBegin_=0;
    void flush(const std::vector<uint8_t>&);
public:
    bool append(PS2Memory&,uint32_t source,uint32_t bytes,bool scratch,const std::vector<uint8_t>&);
    bool hasImages()const noexcept{return !pieces_.empty();}
    void bind(PS2Memory&,std::vector<uint8_t>&);
};
bool submitChain(PS2Memory&,const uint8_t* identity);
bool submitDirect(PS2Memory&,uint32_t source,uint32_t bytes,bool masked=false);
uint64_t submitted(PS2Memory&)noexcept;
bool ownsDma(PS2Memory&)noexcept;
void queueDmaPublication(PS2Memory&,std::function<void()>,bool finalTag);
// Existing FIFO implementation; enqueue never waits while IO is held.
void queueImage(std::shared_ptr<PreparedImage>);
void queueImageBatch(std::shared_ptr<const std::vector<ImageChainPiece>>);
void queuePublication(uint64_t,std::function<void()>);
void rethrowOwnedAccessFailure(PS2Runtime&,uint32_t address);
}
