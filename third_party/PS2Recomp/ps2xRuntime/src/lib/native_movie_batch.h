#pragma once
#include "native_movie_image.h"
#include <cstring>
namespace reo_native_movie {
// Parse command metadata only; no pixels, vertices or numerical shadows.
// One admitted span is a complete literal HOST->LOCAL GIF transfer stream.
inline bool batchableTransferChain(const std::vector<ImageChainPiece>& pieces){
    std::shared_ptr<PreparedImage> leader;uint32_t adRemaining=0;uint64_t imageRemaining=0;size_t images=0;
    for(const auto& piece:pieces){
        if(piece.image){
            if(!piece.control.empty()||adRemaining||!imageRemaining||!piece.image->bytes()||(piece.image->bytes()&15u)||piece.image->bytes()>imageRemaining)return false;
            if(!leader){leader=piece.image;if(!leader->canBatchWith(*leader))return false;}
            else if(leader->epoch()!=piece.image->epoch()||!leader->canBatchWith(*piece.image))return false;
            imageRemaining-=piece.image->bytes();++images;continue;
        }
        if(piece.control.size()&15u)return false;
        for(size_t offset=0;offset<piece.control.size();offset+=16u){
            if(imageRemaining)return false;
            uint64_t low=0,high=0;std::memcpy(&low,piece.control.data()+offset,8);std::memcpy(&high,piece.control.data()+offset+8,8);
            if(adRemaining){
                // Original uploader uses TEXFLUSH, BITBLTBUF, TRXPOS, TRXREG
                // and HOST->LOCAL TRXDIR. No draw, texture read or event allowed.
                if(high!=0x50u&&high!=0x51u&&high!=0x52u&&high!=0x53u&&!(high==0x3fu&&images==0))return false;
                if(high==0x53u&&low!=0)return false;
                --adRemaining;continue;
            }
            const auto loops=uint32_t(low&0x7fffu),kind=uint32_t((low>>58u)&3u);
            if(low&(uint64_t(1)<<46u))return false;
            if(kind==2u){if(!loops)return false;imageRemaining=uint64_t(loops)*16u;}
            else if(kind==0u){if(((low>>60u)&15u)!=1u||high!=0xeu)return false;adRemaining=loops;}
            else return false;
        }
    }
    return images>1u&&!adRemaining&&!imageRemaining;
}
}
