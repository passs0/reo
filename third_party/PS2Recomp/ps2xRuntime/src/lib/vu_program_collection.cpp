#include "vu_program_collection.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <stdexcept>
#include <utility>
#include <unordered_map>
#include <vector>

namespace vu_program_collection {
namespace {
using Digest=std::array<uint8_t,32>;
uint32_t rotate(uint32_t value,unsigned bits) {return (value>>bits)|(value<<(32-bits));}
Digest sha256(const uint8_t* bytes,uint32_t size) {
    static constexpr uint32_t constants[64]={
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    uint32_t state[8]={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    const uint64_t total=((uint64_t(size)+9+63)/64)*64;
    const uint64_t lengthBits=uint64_t(size)*8;
    for(uint64_t base=0;base<total;base+=64) {
        uint32_t words[64]{};
        for(unsigned i=0;i<64;++i) {
            const uint64_t offset=base+i;
            uint8_t value=offset<size?bytes[offset]:offset==size?0x80:0;
            if(offset>=total-8)value=uint8_t(lengthBits>>(8*(total-1-offset)));
            words[i/4]|=uint32_t(value)<<(24-8*(i%4));
        }
        for(unsigned i=16;i<64;++i) {
            const uint32_t a=words[i-15],b=words[i-2];
            words[i]=words[i-16]+(rotate(a,7)^rotate(a,18)^(a>>3))+words[i-7]+(rotate(b,17)^rotate(b,19)^(b>>10));
        }
        uint32_t a=state[0],b=state[1],c=state[2],d=state[3],e=state[4],f=state[5],g=state[6],h=state[7];
        for(unsigned i=0;i<64;++i) {
            const uint32_t t1=h+(rotate(e,6)^rotate(e,11)^rotate(e,25))+((e&f)^(~e&g))+constants[i]+words[i];
            const uint32_t t2=(rotate(a,2)^rotate(a,13)^rotate(a,22))+((a&b)^(a&c)^(b&c));
            h=g;g=f;f=e;e=d+t1;d=c;c=b;b=a;a=t1+t2;
        }
        state[0]+=a;state[1]+=b;state[2]+=c;state[3]+=d;state[4]+=e;state[5]+=f;state[6]+=g;state[7]+=h;
    }
    Digest result{};
    for(unsigned i=0;i<32;++i)result[i]=uint8_t(state[i/4]>>(24-8*(i%4)));
    return result;
}
std::string hex(const Digest& digest) {
    static constexpr char digits[]="0123456789abcdef";
    std::string text(64,'0');
    for(unsigned i=0;i<32;++i){text[i*2]=digits[digest[i]>>4];text[i*2+1]=digits[digest[i]&15];}
    return text;
}
uint64_t number(const char* name,uint64_t fallback,uint64_t maximum) {
    const char* value=std::getenv(name);
    return std::min<uint64_t>(maximum,value?std::strtoull(value,nullptr,0):fallback);
}
struct Configuration {
    bool enabled=false;
    std::filesystem::path directory;
    uint64_t uploadLimit=16384,launchLimit=262144,imageLimit=1024,byteLimit=64*1024*1024;
    Configuration() noexcept {
        try {
            const char* enabledText=std::getenv("REO_VU_PROGRAM_LOG");
            const char* output=std::getenv("REO_VU_PROGRAM_DIR");
            if(!enabledText||!std::strtoull(enabledText,nullptr,0)||!output||!*output)return;
            directory=std::filesystem::path(output);
            uploadLimit=number("REO_VU_PROGRAM_UPLOAD_LIMIT",uploadLimit,1048576);
            launchLimit=number("REO_VU_PROGRAM_LAUNCH_LIMIT",launchLimit,1048576);
            imageLimit=number("REO_VU_PROGRAM_IMAGE_LIMIT",imageLimit,4096);
            byteLimit=number("REO_VU_PROGRAM_BYTE_LIMIT",byteLimit,256*1024*1024);
            enabled=uploadLimit&&launchLimit&&imageLimit&&byteLimit;
        } catch(...) {}
    }
};
const Configuration& configuration(){static const Configuration config;return config;}
struct Image {Digest digest{};std::string name;std::vector<uint8_t> code;};
struct Memory {uint32_t id=0;uint64_t generation=0;size_t image=SIZE_MAX;};
struct State {
    std::mutex mutex;
    bool opened=false,failed=false,stopped=false;
    uint64_t bytes=0,uploads=0,launches=0,event=0;
    std::ofstream output;
    std::unordered_map<const void*,Memory> memories;
    std::vector<Image> images;
};
State& state(){static State instance;return instance;}
bool open(State& state,const Configuration& config) {
    if(state.failed||state.stopped)return false;
    if(state.opened)return true;
    std::filesystem::create_directories(config.directory);
    const auto log=config.directory/"events.jsonl";
    if(std::filesystem::exists(log))throw std::runtime_error("collector output already exists");
    state.output.open(log,std::ios::out|std::ios::binary);
    if(!state.output)throw std::runtime_error("cannot open collector output");
    state.opened=true;
    state.output<<"{\"event\":\"configuration\",\"format\":1,\"classification\":\"diagnostic_observer_not_fps\",\"upload_limit\":"<<config.uploadLimit
        <<",\"launch_limit\":"<<config.launchLimit<<",\"image_limit\":"<<config.imageLimit<<",\"byte_limit\":"<<config.byteLimit<<"}\n";
    state.bytes=uint64_t(state.output.tellp());
    return true;
}
void stop(State& state,const char* reason) {
    if(!state.stopped){state.output<<"{\"event\":\"stopped\",\"reason\":\""<<reason<<"\",\"uploads\":"<<state.uploads<<",\"launches\":"<<state.launches<<"}\n";state.output.flush();state.stopped=true;}
}
void line(State& state,const Configuration& config,const std::string& text) {
    if(state.bytes+text.size()+1>config.byteLimit){stop(state,"byte_limit");return;}
    state.output<<text<<'\n';
    if(!state.output)throw std::runtime_error("collector log write failed");
    state.bytes+=text.size()+1;
}
size_t image(State& state,const Configuration& config,const uint8_t* code,uint32_t codeBytes) {
    const auto digest=sha256(code,codeBytes);
    for(size_t i=0;i<state.images.size();++i)
        if(state.images[i].digest==digest&&state.images[i].code.size()==codeBytes&&std::memcmp(code,state.images[i].code.data(),codeBytes)==0)return i;
    if(state.images.size()>=config.imageLimit){stop(state,"image_limit");return SIZE_MAX;}
    if(state.bytes+codeBytes>config.byteLimit){stop(state,"byte_limit");return SIZE_MAX;}
    Image entry{digest,"image-"+hex(digest)+".bin",std::vector<uint8_t>(code,code+codeBytes)};
    const auto path=config.directory/entry.name;
    if(std::filesystem::exists(path))throw std::runtime_error("collector image path already exists");
    std::ofstream file(path,std::ios::binary);file.write(reinterpret_cast<const char*>(code),codeBytes);file.close();
    if(!file)throw std::runtime_error("collector image write failed");
    state.bytes+=codeBytes;
    const size_t id=state.images.size();state.images.push_back(std::move(entry));
    line(state,config,"{\"event\":\"image\",\"image\":"+std::to_string(id)+",\"sha256\":\""+hex(digest)+"\",\"bytes\":"+std::to_string(codeBytes)+",\"file\":\""+state.images.back().name+"\"}");
    return id;
}
Memory& memory(State& state,const void* identity) {
    auto [entry,inserted]=state.memories.try_emplace(identity);
    if(inserted)entry->second.id=uint32_t(state.memories.size()-1);
    return entry->second;
}
void fail() noexcept {
    // No observer error changes guest execution or throws through runtime.
    try {auto& s=state();std::lock_guard lock(s.mutex);if(!s.failed){s.failed=true;std::fprintf(stderr,"[VU-PROGRAM] collector disabled after I/O or allocation failure\n");}}catch(...){}
}
}
void recordMpg(const void* identity,const uint8_t* code,uint32_t codeBytes,
    uint32_t destination,uint32_t instructions,const uint8_t* payload,uint32_t payloadBytes) noexcept {
    const auto& config=configuration();if(!config.enabled)return;
    try {
        auto& s=state();std::lock_guard lock(s.mutex);if(!open(s,config))return;
        if(!code||!codeBytes||codeBytes>16384||!payload||!payloadBytes||payloadBytes>2048){stop(s,"invalid_span");return;}
        if(s.uploads>=config.uploadLimit){stop(s,"upload_limit");return;}
        auto& m=memory(s,identity);++m.generation;m.image=image(s,config,code,codeBytes);if(m.image==SIZE_MAX)return;
        const auto event=s.event++;
        line(s,config,"{\"event\":\"mpg\",\"sequence\":"+std::to_string(event)+",\"memory\":"+std::to_string(m.id)+",\"generation\":"+std::to_string(m.generation)
            +",\"image\":"+std::to_string(m.image)+",\"sha256\":\""+hex(s.images[m.image].digest)+"\",\"destination_byte\":"+std::to_string(destination)
            +",\"instructions\":"+std::to_string(instructions)+",\"payload_bytes\":"+std::to_string(payloadBytes)+",\"payload_sha256\":\""+hex(sha256(payload,payloadBytes))+"\"}");
        ++s.uploads;s.output.flush();
    }catch(...){fail();}
}
void recordLaunch(const void* identity,const uint8_t* code,uint32_t codeBytes,
    uint32_t startPc,uint32_t maxPairs,uint32_t itop) noexcept {
    const auto& config=configuration();if(!config.enabled)return;
    try {
        auto& s=state();std::lock_guard lock(s.mutex);if(!open(s,config))return;
        if(!code||!codeBytes||codeBytes>16384){stop(s,"invalid_span");return;}
        if(s.launches>=config.launchLimit){stop(s,"launch_limit");return;}
        auto& m=memory(s,identity);
        // Enabled-only full comparison also detects initialization/reset/non-MPG mutation.
        if(m.image==SIZE_MAX||s.images[m.image].code.size()!=codeBytes||std::memcmp(code,s.images[m.image].code.data(),codeBytes)!=0) {
            m.image=image(s,config,code,codeBytes);if(m.image==SIZE_MAX)return;
            line(s,config,"{\"event\":\"entry_image_change\",\"memory\":"+std::to_string(m.id)+",\"generation\":"+std::to_string(m.generation)+",\"image\":"+std::to_string(m.image)+"}");
        }
        line(s,config,"{\"event\":\"launch\",\"sequence\":"+std::to_string(s.event++)+",\"memory\":"+std::to_string(m.id)+",\"generation\":"+std::to_string(m.generation)
            +",\"image\":"+std::to_string(m.image)+",\"sha256\":\""+hex(s.images[m.image].digest)+"\",\"start_pc\":"+std::to_string(startPc)
            +",\"max_pairs\":"+std::to_string(maxPairs)+",\"itop\":"+std::to_string(itop)+"}");
        ++s.launches;if((s.launches&255)==0)s.output.flush();
    }catch(...){fail();}
}
bool currentIdentity(const void* identity,uint64_t& generation,uint64_t& hash) noexcept {
    if(!configuration().enabled)return false;
    try {
        auto& s=state();std::lock_guard lock(s.mutex);
        const auto found=s.memories.find(identity);
        if(found==s.memories.end()||found->second.image==SIZE_MAX||s.failed||s.stopped)return false;
        generation=found->second.generation;hash=0;
        for(unsigned i=0;i<8;++i)hash=(hash<<8)|s.images[found->second.image].digest[i];
        return true;
    }catch(...){return false;}
}
}
