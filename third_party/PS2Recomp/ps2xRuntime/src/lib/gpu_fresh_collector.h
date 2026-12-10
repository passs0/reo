#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>
namespace reo_gpu_catalog_capture {
struct Identity {
    std::string digest;uint64_t bindingId=0;
    std::array<uint8_t,16384> image{};std::vector<uint32_t> entries;
};
struct Meta {uint32_t magic=0x43415556u,version=1,stateBytes=632,dataBytes=16384,entryPC=0,top=0,itop=0,resume=0;};
static_assert(sizeof(Meta)==32);
// Optional, bounded diagnostic raw capture, installed before boot by root.
// Call immediately before actual fresh VU dispatch, ahead of either native or
// original interpreter. It does no geometry work and is not a live producer.
class FreshCollector {
    std::filesystem::path directory_;
    std::vector<Identity> identities_;
    std::set<std::tuple<uint64_t,uint32_t,uint32_t>> captured_;
    std::ofstream index_;
    unsigned unknownImages_=0,unknownEntries_=0;
    static void write(const std::filesystem::path& p,const void* data,size_t size) {
        if(std::filesystem::exists(p))throw std::runtime_error("Refuse existing fresh VU proof capture");
        std::ofstream f(p,std::ios::binary);f.write(static_cast<const char*>(data),size);
        if(!f)throw std::runtime_error("Failed fresh VU proof capture");
    }
public:
    enum class Result {Captured,AlreadyCaptured,ResumeIgnored,UnknownImage,UnknownEntry};
    FreshCollector(std::filesystem::path directory,std::vector<Identity> identities)
        :directory_(std::move(directory)),identities_(std::move(identities)) {
        if(identities_.size()!=8||std::filesystem::exists(directory_))
            throw std::invalid_argument("Fresh collector requires exact eight identities and a new output directory");
        std::set<uint64_t> ids;
        for(const auto& i:identities_)if(!i.bindingId||i.digest.size()!=64||i.entries.empty()||!ids.insert(i.bindingId).second)
            throw std::invalid_argument("Incomplete/duplicate fresh collector identity");
        std::filesystem::create_directories(directory_);index_.open(directory_/"events.jsonl");
        if(!index_)throw std::runtime_error("Fresh collector index allocation failed");
    }
    Result record(const uint8_t* image,const uint8_t* bank,const void* rawState,size_t stateBytes,
                  uint32_t entryPC,uint32_t top,uint32_t itop,bool resume=false) {
        if(resume)return Result::ResumeIgnored;
        if(!image||!bank||!rawState||stateBytes!=632||entryPC>=16384||(entryPC&7)||top>1023||itop>1023)
            throw std::invalid_argument("Incomplete fresh VU proof input");
        const Identity* identity=nullptr;
        for(const auto& i:identities_)if(std::memcmp(image,i.image.data(),16384)==0){identity=&i;break;}
        if(!identity){if(++unknownImages_<=8){index_<<"{\"event\":\"unknown_image\",\"PC\":"<<entryPC<<"}\n";index_.flush();}return Result::UnknownImage;}
        bool known=false;for(auto pc:identity->entries)known|=pc==entryPC;
        if(!known){if(++unknownEntries_<=8){index_<<"{\"event\":\"unknown_entry\",\"sha256\":\""<<identity->digest<<"\",\"PC\":"<<entryPC<<"}\n";index_.flush();}return Result::UnknownEntry;}
        // Two actual TOP halves per image/entry. Never fabricate a bank or
        // imply that unobserved starts were captured from a different context.
        const uint32_t half=top>>9;
        if(!captured_.insert({identity->bindingId,entryPC,half}).second)return Result::AlreadyCaptured;
        const std::string stem=identity->digest.substr(0,12)+"-PC"+std::to_string(entryPC)+"-bank"+std::to_string(half);
        Meta meta{};meta.entryPC=entryPC;meta.top=top;meta.itop=itop;
        write(directory_/(stem+".code.bin"),image,16384);write(directory_/(stem+".state.bin"),rawState,632);
        write(directory_/(stem+".data.bin"),bank,16384);write(directory_/(stem+".meta.bin"),&meta,sizeof(meta));
        index_<<"{\"event\":\"captured\",\"stem\":\""<<stem<<"\",\"sha256\":\""<<identity->digest<<"\",\"PC\":"<<entryPC<<",\"TOP\":"<<top<<",\"ITOP\":"<<itop<<"}\n";index_.flush();
        if(!index_)throw std::runtime_error("Failed fresh proof index write");return Result::Captured;
    }
    size_t captures()const noexcept{return captured_.size();}
    unsigned unknownImages()const noexcept{return unknownImages_;}
    unsigned unknownEntries()const noexcept{return unknownEntries_;}
};
}
