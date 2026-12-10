#pragma once
#include "gpu_fresh_collector.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <mutex>
#include <sstream>

namespace reo_gpu_resume_capture {
using Identity=reo_gpu_catalog_capture::Identity;
using Meta=reo_gpu_catalog_capture::Meta;
struct Ticket {std::string resumeStem,continuityStem;uint32_t ordinal=0;};
class Collector {
    std::vector<Identity> identities_;
    std::filesystem::path resumeDirectory_,continuityDirectory_;
    std::ofstream resumeIndex_,continuityIndex_;
    std::set<std::tuple<uint64_t,uint32_t,uint32_t>> captured_;
    uint32_t resumeLimit_=128,continuityLimit_=64,continuityCount_=0,unknown_=0;
    uint64_t writtenBytes_=0;
    static constexpr uint64_t ByteBudget=16u*1024u*1024u;
    bool continuityArmed_=false,continuityStopped_=false,continuityOutstanding_=false;
    std::string startImage_;
    uint32_t startSelector_=std::numeric_limits<uint32_t>::max();
    double afterSeconds_=0;
    std::chrono::steady_clock::time_point created_=std::chrono::steady_clock::now();
    const Identity* identify(const uint8_t* code)const {
        for(const auto& i:identities_)if(std::memcmp(code,i.image.data(),16384)==0)return &i;
        return nullptr;
    }
    void write(const std::filesystem::path& p,const void* data,size_t size) {
        if(!data||writtenBytes_+size>ByteBudget||std::filesystem::exists(p))
            throw std::runtime_error("Resume/continuity capture budget or immutable-file violation");
        std::ofstream file(p,std::ios::binary);file.write(static_cast<const char*>(data),size);file.flush();
        if(!file)throw std::runtime_error("Incomplete readonly resume capture");
        writtenBytes_+=size;
    }
    static void openDirectory(const std::filesystem::path& path,std::ofstream& index) {
        if(path.empty())return;
        if(std::filesystem::exists(path))throw std::runtime_error("Readonly collector requires a new directory");
        std::filesystem::create_directories(path);index.open(path/"events.jsonl");
        if(!index)throw std::runtime_error("Readonly capture index allocation failed");
    }
    void pre(const std::filesystem::path& directory,const std::string& stem,const uint8_t* code,
             const uint8_t* bank,const void* state,const Meta& meta,const void* regs,size_t regBytes) {
        write(directory/(stem+".code.bin"),code,16384);write(directory/(stem+".state.bin"),state,632);
        write(directory/(stem+".data.bin"),bank,16384);write(directory/(stem+".vif-regs.bin"),regs,regBytes);
        write(directory/(stem+".meta.bin"),&meta,sizeof(meta));
    }
    static void event(std::ofstream& index,const char* eventName,const std::string& stem,
                      const Identity& identity,const Meta& meta,uint32_t ordinal) {
        index<<"{\"event\":\""<<eventName<<"\",\"stem\":\""<<stem<<"\",\"sha256\":\""<<identity.digest
             <<"\",\"bindingId\":"<<identity.bindingId<<",\"PC\":"<<meta.entryPC<<",\"TOP\":"<<meta.top
             <<",\"ITOP\":"<<meta.itop<<",\"resume\":"<<meta.resume<<",\"ordinal\":"<<ordinal<<"}\n";
        index.flush();if(!index)throw std::runtime_error("Readonly capture index failed");
    }
public:
    Collector(std::vector<Identity> identities,std::filesystem::path resumeDirectory,
              std::filesystem::path continuityDirectory,uint32_t resumeLimit,uint32_t continuityLimit,
              std::string startImage,uint32_t startSelector,double afterSeconds)
        :identities_(std::move(identities)),resumeDirectory_(std::move(resumeDirectory)),
         continuityDirectory_(std::move(continuityDirectory)),resumeLimit_(resumeLimit),continuityLimit_(continuityLimit),
         startImage_(std::move(startImage)),startSelector_(startSelector),afterSeconds_(afterSeconds) {
        if(identities_.size()!=8||!resumeLimit_||resumeLimit_>128||!continuityLimit_||continuityLimit_>128||afterSeconds_<0)
            throw std::invalid_argument("Resume collector requires eight identities and bounded limits");
        std::set<uint64_t> ids;
        for(const auto& i:identities_){
            if(!i.bindingId||i.digest.size()!=64||!ids.insert(i.bindingId).second)
                throw std::invalid_argument("Incomplete readonly resume identity");
            for(const auto c:i.digest)if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))
                throw std::invalid_argument("Nonhex readonly resume identity");
        }
        if(!startImage_.empty()&&startImage_.size()!=64)throw std::invalid_argument("Continuity start image must be full SHA256");
        if(!resumeDirectory_.empty()&&resumeDirectory_==continuityDirectory_)
            throw std::invalid_argument("Resume and continuity directories must differ");
        openDirectory(resumeDirectory_,resumeIndex_);openDirectory(continuityDirectory_,continuityIndex_);
    }
    Ticket begin(const uint8_t* code,const uint8_t* bank,const void* state,size_t bytes,uint32_t pc,
                 uint32_t top,uint32_t itop,bool resume,const void* regs,size_t regBytes) {
        if(!code||!bank||!state||bytes!=632||pc>=16384||(pc&7u)||top>1023||itop>1023||!regs||!regBytes||regBytes>512)
            throw std::invalid_argument("Incomplete actual readonly launch boundary");
        uint32_t rawPC=0;std::memcpy(&rawPC,static_cast<const uint8_t*>(state)+604,4);
        if(resume&&pc!=rawPC)throw std::invalid_argument("MSCNT metadata must use actual resident prestate PC");
        Ticket ticket;const auto* identity=identify(code);
        if(!identity){
            if(resume&&resumeIndex_&&++unknown_<=8){resumeIndex_<<"{\"event\":\"unknown_resume_image\",\"PC\":"<<pc<<"}\n";resumeIndex_.flush();}
            if(continuityArmed_&&!continuityStopped_){continuityStopped_=true;continuityIndex_<<"{\"event\":\"cut_unknown_image\",\"PC\":"<<pc<<"}\n";continuityIndex_.flush();}
            return ticket;
        }
        Meta meta{};meta.entryPC=pc;meta.top=top;meta.itop=itop;meta.resume=resume?1u:0u;
        if(resume&&!resumeDirectory_.empty()&&captured_.size()<resumeLimit_){
            // Actual PC and actual TOP, with no fresh-entry whitelist. All PC
            // values remain bounded by the global cap; no synthetic resume.
            const auto key=std::make_tuple(identity->bindingId,pc,top);
            if(captured_.insert(key).second){
                ticket.resumeStem=identity->digest.substr(0,12)+"-resumePC"+std::to_string(pc)+"-TOP"+std::to_string(top);
                pre(resumeDirectory_,ticket.resumeStem,code,bank,state,meta,regs,regBytes);
                event(resumeIndex_,"resume_pre",ticket.resumeStem,*identity,meta,uint32_t(captured_.size()-1));
            }
        }
        if(!continuityDirectory_.empty()&&!continuityStopped_){
            if(continuityOutstanding_){
                continuityStopped_=true;continuityIndex_<<"{\"event\":\"cut_missing_previous_native_return\"}\n";continuityIndex_.flush();
                return ticket;
            }
            if(!continuityArmed_){
                uint32_t selector=0;std::memcpy(&selector,bank+(top&1023u)*16u,4);selector&=65535u;
                const double elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-created_).count();
                continuityArmed_=elapsed>=afterSeconds_&&(startImage_.empty()||identity->digest==startImage_)&&
                    (startSelector_==std::numeric_limits<uint32_t>::max()||selector==startSelector_);
            }
            if(continuityArmed_&&continuityCount_<continuityLimit_){
                // EVERY adjacent launch after arming, including fresh and
                // resume. Do not deduplicate or silently skip an image change.
                ticket.ordinal=continuityCount_++;char ordinal[32];std::snprintf(ordinal,sizeof(ordinal),"call-%04u",ticket.ordinal);
                ticket.continuityStem=ordinal;
                continuityOutstanding_=true;
                pre(continuityDirectory_,ticket.continuityStem,code,bank,state,meta,regs,regBytes);
                event(continuityIndex_,"adjacent_pre",ticket.continuityStem,*identity,meta,ticket.ordinal);
            }
        }
        return ticket;
    }
    void finish(const Ticket& ticket,const uint8_t* code,const uint8_t* bank,const void* state,size_t bytes,
                const void* regs,size_t regBytes) {
        if(ticket.resumeStem.empty()&&ticket.continuityStem.empty())return;
        if(!code||!bank||!state||bytes!=632||!regs||!regBytes||regBytes>512)
            throw std::invalid_argument("Incomplete native-return observation");
        auto post=[&](const std::filesystem::path& directory,const std::string& stem){
            if(stem.empty())return;
            write(directory/(stem+".native-post-state.bin"),state,632);
            write(directory/(stem+".native-post-data.bin"),bank,16384);
            write(directory/(stem+".native-post-vif-regs.bin"),regs,regBytes);
            // This records actual native/original-path return. It is NOT
            // independent original gold and contains no ordered packet tape.
            const uint32_t marker[]{0x3154414eu,1u,632u,16384u,uint32_t(regBytes),1u};
            write(directory/(stem+".native-return.complete.bin"),marker,sizeof(marker));
        };
        post(resumeDirectory_,ticket.resumeStem);post(continuityDirectory_,ticket.continuityStem);
        if(!ticket.continuityStem.empty()){
            if(!continuityOutstanding_)throw std::runtime_error("Duplicate/out-of-order native continuity return");
            continuityOutstanding_=false;
            continuityIndex_<<"{\"event\":\"adjacent_native_return\",\"stem\":\""<<ticket.continuityStem
                            <<"\",\"ordinal\":"<<ticket.ordinal<<",\"independent_original_gold\":false}\n";
            if(continuityCount_==continuityLimit_&&!continuityStopped_){
                continuityStopped_=true;const uint32_t complete[]{0x31544341u,1u,continuityCount_,1u};
                write(continuityDirectory_/"burst-return.complete.bin",complete,sizeof(complete));
            }
            continuityIndex_.flush();if(!continuityIndex_)throw std::runtime_error("Continuity return index failed");
        }
    }
};
}
