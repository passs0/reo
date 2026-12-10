#include "vu_native_geometry_route.h"
#include "runtime/ps2_vu1.h"
#include <atomic>
#include <cstring>
#include <limits>
namespace vu_native_geometry {
namespace {
std::atomic<const ProgramTable*> published{nullptr};
bool disjoint(const void* a,size_t an,const void* b,size_t bn) noexcept {
    const uintptr_t x=reinterpret_cast<uintptr_t>(a),y=reinterpret_cast<uintptr_t>(b);
    const uintptr_t max=std::numeric_limits<uintptr_t>::max();
    if(!a||!b||x>max-an||y>max-bn)return false;
    return x+an<=y||y+bn<=x;
}
}
bool registerProgramTable(const ProgramTable* table) noexcept {
    if(!table||!table->count){published.store(nullptr,std::memory_order_release);return true;}
    if(!table->programs||table->count>64)return false;
    for(uint32_t i=0;i<table->count;++i) {
        const auto& p=table->programs[i];const auto* legacy=p.legacyProgram;
        if(!legacy||!legacy->exactCodeImage||!legacy->codeBytes||legacy->codeBytes>16384||
           (legacy->codeBytes&7u)||!legacy->dataBytes||legacy->dataBytes>16384||!p.entryLoops)return false;
        const uint32_t comparedBytes=vu_specialized::codeComparisonBytes(legacy);
        for(uint32_t j=0;j<i;++j)if(table->programs[j].legacyProgram==legacy)return false;
        for(uint32_t entry=0;entry<legacy->codeBytes/8;++entry) {
            const auto* loop=p.entryLoops[entry];if(!loop)continue;
            if(!loop->execute||!loop->minPairs||loop->firstPC!=entry*8||
               (loop->lastPC&7u)||loop->lastPC<loop->firstPC||loop->lastPC>=legacy->codeBytes||
               loop->lastPC+8u>comparedBytes||
               loop->minPairs>legacy->codeBytes/8)return false;
            if((loop->legalExits==nullptr)!=(loop->legalExitCount==0u) ||
               loop->legalExitCount>maxLegalExits)return false;
            for(uint32_t i=0u;i<loop->legalExitCount;++i) {
                const Exit& exit=loop->legalExits[i];
                if((exit.pc&7u)||(exit.target&7u)||exit.pc>=legacy->codeBytes||
                   exit.target<loop->firstPC||exit.target>loop->lastPC)return false;
                for(uint32_t j=0u;j<i;++j)
                    if(loop->legalExits[j].pc==exit.pc&&loop->legalExits[j].target==exit.target)
                        return false;
            }
            for(uint32_t pc=loop->firstPC;pc<=loop->lastPC;pc+=8) {
                uint32_t lower,upper;std::memcpy(&lower,legacy->exactCodeImage+pc,4);
                std::memcpy(&upper,legacy->exactCodeImage+pc+4,4);
                if(upper&0x40000000u)return false;
                if(!(upper&0x80000000u)&&((lower>>25)&127u)==64u&&(lower&2047u)==0x6fcu)return false;
            }
        }
    }
    published.store(table,std::memory_order_release);return true;
}
uint32_t registeredProgramCount() noexcept {const auto* table=published.load(std::memory_order_acquire);return table?table->count:0;}
const Program* selectProgram(const vu_specialized::Program* legacy,const uint8_t* code,
    uint32_t codeBytes,const uint8_t* data,uint32_t dataBytes,const VU1State* state,bool captureActive) noexcept {
    if(!legacy||captureActive)return nullptr;
    const auto* table=published.load(std::memory_order_acquire);if(!table)return nullptr;
    if(codeBytes!=legacy->codeBytes||dataBytes!=legacy->dataBytes||
       !disjoint(state,sizeof(VU1State),code,codeBytes)||!disjoint(state,sizeof(VU1State),data,dataBytes)||
       !disjoint(code,codeBytes,data,dataBytes))return nullptr;
    for(uint32_t i=0;i<table->count;++i)if(table->programs[i].legacyProgram==legacy)return table->programs+i;
    return nullptr;
}
}
