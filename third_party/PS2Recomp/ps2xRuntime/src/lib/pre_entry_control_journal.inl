#pragma once
#include "pre_entry_control_journal.h"
#include "parent_first_entry.h"
#include <map>
#include <mutex>
#include <optional>
#include <array>
#include <limits>

namespace reo_parent_natural {
struct PreEntryControlGeneration {
    const uint64_t id;PS2Runtime* const runtime;const void* ram=nullptr;
    std::atomic<bool> active{true},frozen{false};
    PreEntryControlGeneration(uint64_t n,PS2Runtime& rt):id(n),runtime(&rt){}
};
class PreEntryControlWrite final {
    friend class PreEntryControlJournalCore;
    std::shared_ptr<const PreEntryControlGeneration> generation_;
    PreEntryIntegerSourceHandle source_;uint32_t at_,bytes_,pc_,word_;uint64_t ordinal_;
    std::array<uint8_t,16> data_{};mutable bool completed_=false;
    PreEntryControlWrite(std::shared_ptr<const PreEntryControlGeneration> generation,PreEntryIntegerSourceHandle source,
      uint32_t at,uint32_t bytes,uint32_t pc,uint32_t word,uint64_t ordinal,const void* data)
      :generation_(std::move(generation)),source_(std::move(source)),at_(at),bytes_(bytes),pc_(pc),word_(word),ordinal_(ordinal){std::memcpy(data_.data(),data,bytes);}
};
class PreEntryControlJournalCore final {
    static constexpr uint32_t Descriptor=0x2afef0u,Table=0x29fef0u,Count=4096u;
    struct Word {uint32_t bits=0,pc=0,opcode=0;uint64_t ordinal=0;uint8_t mask=0;
        int32_t task=-1;std::shared_ptr<const void> storage;PS2Runtime::RecompiledFunction body=nullptr;};
    struct State {
        std::shared_ptr<PreEntryControlGeneration> generation;
        std::map<uint32_t,Word> words;PreEntryControlWriteHandle pending;
        uint64_t nextWriter=1;bool failed=false,countComplete=false,tableComplete=false,poolInitialized=false;
        uint32_t nextPointerByte=Table;R5900Context* initializingContext=nullptr;int32_t initializingTask=-1;
        explicit State(std::shared_ptr<PreEntryControlGeneration> g):generation(std::move(g)){}
    };
    inline static std::mutex mutex_;
    inline static std::map<PS2Runtime*,std::unique_ptr<State>> states_;
    inline static uint64_t nextGeneration_=1;
    static uint32_t reg(const R5900Context& ctx,uint32_t r){uint32_t n=0;if(r)std::memcpy(&n,&ctx.r[r],4);return n;}
    static bool intersects(uint32_t a,uint32_t n,uint32_t b,uint32_t m){return uint64_t(a)<uint64_t(b)+m&&uint64_t(b)<uint64_t(a)+n;}
    static void invalidate(State& state,uint32_t at,uint32_t bytes){
        auto i=state.words.lower_bound(at&~3u);while(i!=state.words.end()&&uint64_t(i->first)<uint64_t(at)+bytes)i=state.words.erase(i);
        if(intersects(at,bytes,Descriptor,4)||intersects(at,bytes,Descriptor+8,4)){
            state.countComplete=false;state.tableComplete=false;state.poolInitialized=false;state.nextPointerByte=Table;
        }
    }
    static bool completeWord(const State& state,uint32_t address){auto i=state.words.find(address);return i!=state.words.end()&&i->second.mask==15u&&i->second.ordinal;}
    static bool poolStore(State& state,const PreEntryIntegerSource& source,uint32_t at,uint32_t bytes,uint32_t pc,uint32_t word){
        struct Site{uint32_t pc,word;uint8_t bytes;};
        static constexpr Site sites[]={{0x1a0da0u,0xac860000u,4},{0x1a0da4u,0xac850008u,4},{0x1a5b18u,0xa0850000u,1},
          {0x1a0edcu,0xac850000u,4},{0x1a0f1cu,0xac640000u,4},{0x1a1074u,0xac480000u,4},{0x1a1110u,0xac460000u,4},{0x1a11a8u,0xac430000u,4},{0x1a122cu,0xac430000u,4},
          {0x1a13d8u,0xac400000u,4},{0x1a1470u,0xae120000u,4},{0x1a14c0u,0xae120000u,4},{0x1a1534u,0xae120000u,4},{0x1a1578u,0xae120000u,4}};
        const Site* site=nullptr;for(const auto& s:sites)if(s.pc==pc)site=&s;
        if(!site)return false;
        if(site->word!=word||site->bytes!=bytes)throw std::invalid_argument("Pre-entry pool writer differs from exact original store");
        const auto& ctx=source.context();
        if(pc==0x1a0da0u||pc==0x1a0da4u){
            if(source.entry()!=0x1a0da0u||source.parentEntry()!=0x1a0d10u||
              !source.parentBodyIdentity()||source.runtime().lookupFunction(0x1a0d10u)!=source.parentBodyIdentity()||
              state.poolInitialized||reg(ctx,4)!=Descriptor||reg(ctx,5)!=Table||reg(ctx,6)!=Count||
              at!=(pc==0x1a0da0u?Descriptor:Descriptor+8u))throw std::invalid_argument("Pre-entry pool initialization lost its original caller/operands");
            return true;
        }
        if(pc==0x1a5b18u){
            if(at<Table||at>=Table+Count*16u||(at-Table)%16u>=4u)return false;
            if(state.poolInitialized){
                const uint32_t index=reg(ctx,16u),offset=reg(ctx,7u);
                if(source.entry()!=0x1a5b10u||source.parentEntry()!=0x1a1600u||!source.parentBodyIdentity()||
                   source.runtime().lookupFunction(0x1a1600u)!=source.parentBodyIdentity()||
                   !completeWord(state,Descriptor)||!completeWord(state,Descriptor+8u)||index>=Count||offset>=4u||
                   reg(ctx,5u)!=0u||reg(ctx,6u)!=16u||at!=Table+index*16u+offset)
                    throw std::invalid_argument("Pre-entry free-slot pointer clear lost actual 1A1600 body/index/zero/width lineage");
                return true;
            }
            if(source.entry()!=0x1a5b10u||!state.countComplete||!state.tableComplete||state.poolInitialized||
              state.initializingContext!=&ctx||state.initializingTask!=source.task()||at!=state.nextPointerByte||
              reg(ctx,5)!=0u||reg(ctx,6)!=Count*16u||reg(ctx,7)!=at-Table)
                throw std::invalid_argument("Pre-entry pointer clear lost its exact completed initializer cursor");
            return true;
        }
        if(!state.poolInitialized||!completeWord(state,Descriptor)||!completeWord(state,Descriptor+8u)||
          at<Table||at>=Table+Count*16u||(at-Table)%16u||bytes!=4)
            throw std::invalid_argument("Pre-entry pool pointer lacks completed descriptor/table lineage");
        if(pc>=0x1a1470u){if(source.entry()!=0x1a13f0u||reg(ctx,17)!=Descriptor)throw std::invalid_argument("Pre-entry relocation lost original scope");return true;}
        if((pc==0x1a0edcu||pc==0x1a0f1cu)&&source.entry()!=0x1a0e10u)throw std::invalid_argument("Pool linear allocation pointer lacks exact original 1A0E10 body");
        const bool free=pc==0x1a13d8u;
        if(free?(source.entry()!=0x1a1370u&&source.entry()!=0x1a0e10u):(source.entry()!=0x1a0f70u&&source.entry()!=0x1a0e10u))
            throw std::invalid_argument("Pre-entry pointer store came from another body");
        if(reg(ctx,free?4u:19u)!=Descriptor)throw std::invalid_argument("Pre-entry pointer store lost its actual descriptor operand");
        return true;
    }
    static State& exact(PS2Runtime& rt,const void* ram){
        auto i=states_.find(&rt);if(i==states_.end()||!i->second->generation->active.load(std::memory_order_acquire)||rt.isStopRequested())throw std::runtime_error("Pre-entry control journal has no live actual Runtime generation");
        auto& s=*i->second;if(ram!=rt.memory().getRDRAM()||!ram)throw std::invalid_argument("Pre-entry journal has foreign RAM");
        if(!s.generation->ram)s.generation->ram=ram;
        if(s.generation->ram!=ram||s.failed)throw std::runtime_error("Pre-entry RAM generation changed or writer failed");return s;
    }
public:
    static void registerRuntime(PS2Runtime& rt){std::lock_guard lock(mutex_);
        if(states_.contains(&rt)||nextGeneration_==UINT64_MAX)throw std::runtime_error("Repeated/exhausted actual pre-entry Runtime registration");
        auto generation=std::make_shared<PreEntryControlGeneration>(nextGeneration_,rt);
        states_.emplace(&rt,std::make_unique<State>(std::move(generation)));++nextGeneration_;
    }
    static void stopRuntime(PS2Runtime& rt)noexcept{try{std::lock_guard lock(mutex_);auto i=states_.find(&rt);if(i!=states_.end()){i->second->generation->active.store(false,std::memory_order_release);states_.erase(i);}}catch(...){}}
    static void unknown(const void* ram,uint32_t at,uint32_t bytes){
        if(!actualFirstEntryEnrollmentRequested()||!bytes)return;std::lock_guard lock(mutex_);
        for(auto& [runtime,ptr]:states_){auto& s=*ptr;if(s.generation->ram!=ram||s.generation->frozen.load(std::memory_order_acquire))continue;
            invalidate(s,at,bytes);if(s.pending&&intersects(at,bytes,s.pending->at_,s.pending->bytes_))s.failed=true;
        }
    }
    static void runtimeRamWrite(const void* ram,uint32_t at,const void* data,uint32_t bytes){
        if(!actualFirstEntryEnrollmentRequested()||!bytes)return;
        if(!data||at>=0x2000000u||bytes>0x2000000u-at)throw std::out_of_range("Pre-entry Runtime RAM store crosses its actual bank");
        std::lock_guard lock(mutex_);
        for(auto& [runtime,ptr]:states_){auto& s=*ptr;
            if(runtime->memory().getRDRAM()!=ram||!s.generation->active.load(std::memory_order_acquire)||s.generation->frozen.load(std::memory_order_acquire))continue;
            if(s.failed)throw std::runtime_error("Runtime RAM store reached failed pre-entry history");
            if(s.pending){const auto& p=*s.pending;
                // The original guarded special-address write calls the real
                // Runtime memory API inside its already prepared transaction.
                // Exact bits alone never waive unknown-writer invalidation.
                if(p.generation_==s.generation&&!p.completed_&&p.ordinal_==s.nextWriter&&p.at_==at&&p.bytes_==bytes&&
                   p.source_->ramIdentity()==ram&&actualPreEntryIntegerSource==p.source_&&
                   (p.source_->kind()==PreEntryIntegerSource::Kind::Pool||(p.source_->pc()==p.pc_&&p.source_->word()==p.word_))&&
                   reo_source_instrumentation::actualInstructionOrigin.pc==p.pc_&&
                   reo_source_instrumentation::actualInstructionOrigin.word==p.word_&&
                   bytes<=p.data_.size()&&!std::memcmp(p.data_.data(),data,bytes)){
                    p.source_->requireCurrent();
                    if(p.source_->context().pc!=p.pc_)throw std::invalid_argument("Prepared Runtime store lost original current PC");
                    uint32_t opcode=0;std::memcpy(&opcode,static_cast<const uint8_t*>(ram)+p.pc_,4u);
                    if(opcode!=p.word_)throw std::invalid_argument("Prepared Runtime store lost its original opcode");
                    return;
                }
                if(intersects(at,bytes,p.at_,p.bytes_)){s.failed=true;invalidate(s,at,bytes);throw std::runtime_error("Unreviewed Runtime RAM store overtook a different prepared original write");}
            }
            invalidate(s,at,bytes);
        }
    }
    static PreEntryControlWriteHandle prepare(PS2Runtime& rt,const void* ram,R5900Context& ctx,uint32_t at,const void* data,uint32_t bytes,const reo_source_instrumentation::InstructionOrigin& origin){
        if(!actualFirstEntryEnrollmentRequested())return {};
        if(!bytes||at>=0x2000000u||bytes>0x2000000u-at)throw std::out_of_range("Pre-entry control store crosses RAM");
        std::lock_guard lock(mutex_);auto& s=exact(rt,ram);if(s.generation->frozen.load(std::memory_order_acquire))return {};
        if(s.pending)throw std::runtime_error("Pre-entry source writer overtook an unfinished store");
        auto source=actualPreEntryIntegerSource;
        if(!source){invalidate(s,at,bytes);return {};}
        // A nested unreviewed body never inherits its caller's last store
        // marker. Pool scopes likewise certify only their twelve exact sites.
        if(source->kind()==PreEntryIntegerSource::Kind::Queue&&(source->pc()!=origin.pc||source->word()!=origin.word)){
            invalidate(s,at,bytes);return {};
        }
        if(source->kind()==PreEntryIntegerSource::Kind::Pool){bool known=false;
            for(uint32_t pc:{0x1a0da0u,0x1a0da4u,0x1a5b18u,0x1a0edcu,0x1a0f1cu,0x1a1074u,0x1a1110u,0x1a11a8u,0x1a122cu,
                            0x1a13d8u,0x1a1470u,0x1a14c0u,0x1a1534u,0x1a1578u})if(origin.pc==pc)known=true;
            if(!known){invalidate(s,at,bytes);return {};}
        }
        source->requireCurrent();
        if(&source->runtime()!=&rt||&source->context()!=&ctx||source->ramIdentity()!=ram||!data||bytes>16u||origin.pc!=ctx.pc||origin.pc>=0x2000000u-3u)
            throw std::invalid_argument("Pre-entry source scope differs from actual compiled store");
        uint32_t code;std::memcpy(&code,static_cast<const uint8_t*>(ram)+origin.pc,4);
        if(code!=origin.word)throw std::invalid_argument("Pre-entry source opcode differs from actual original bytes");
        const uint32_t op=code>>26u,rs=(code>>21u)&31u,regIndex=(code>>16u)&31u;
        const uint32_t address=(reg(ctx,rs)+uint32_t(int32_t(int16_t(code))))&0x1ffffffu;
        const uint32_t expectedBytes=op==0x28u?1u:op==0x29u?2u:op==0x2bu?4u:op==0x3fu?8u:op==0x1fu?16u:0u;
        if(at!=address||bytes!=expectedBytes||!expectedBytes)throw std::invalid_argument("Pre-entry integer store differs from exact operands/width");
        std::array<uint8_t,16> value{};if(regIndex)std::memcpy(value.data(),&ctx.r[regIndex],bytes);
        if(std::memcmp(value.data(),data,bytes))throw std::invalid_argument("Pre-entry source bytes differ from the original integer store");
        if(source->kind()==PreEntryIntegerSource::Kind::Pool){if(!poolStore(s,*source,at,bytes,origin.pc,code)){invalidate(s,at,bytes);return {};}}
        else if(source->pc()!=origin.pc||source->word()!=code)throw std::invalid_argument("Queue source differs from its immutable compiled marker");
        if(s.nextWriter==UINT64_MAX||s.words.size()>65536u-(bytes+3u)/4u)throw std::runtime_error("Pre-entry integer history exhausted");
        auto permit=PreEntryControlWriteHandle(new PreEntryControlWrite(s.generation,source,at,bytes,origin.pc,code,s.nextWriter,data));
        // Every allocation completes before the original CPU mutation.
        for(uint32_t k=0;k<bytes;++k)s.words.try_emplace((at+k)&~3u);
        s.pending=permit;return permit;
    }
    static void complete(const PreEntryControlWriteHandle& permit){
        if(!permit)return;std::lock_guard lock(mutex_);auto& s=exact(permit->source_->runtime(),permit->source_->ramIdentity());
        if(s.pending!=permit||permit->completed_||s.generation!=permit->generation_||s.nextWriter!=permit->ordinal_)throw std::runtime_error("Pre-entry completion lost its actual prepared writer");
        permit->source_->requireCurrent();const auto& ctx=permit->source_->context();
        if(ctx.pc!=permit->pc_||std::memcmp(static_cast<const uint8_t*>(s.generation->ram)+permit->at_,permit->data_.data(),permit->bytes_))throw std::runtime_error("Original CPU store did not complete its exact authored bytes");
        for(uint32_t k=0;k<permit->bytes_;++k){const uint32_t a=permit->at_+k;auto& w=s.words.at(a&~3u);const uint32_t shift=(a&3u)*8u;
            w.bits=(w.bits&~(255u<<shift))|(uint32_t(permit->data_[k])<<shift);w.mask|=uint8_t(1u<<(a&3u));
            w.pc=permit->pc_;w.opcode=permit->word_;w.ordinal=permit->ordinal_;w.task=permit->source_->task();w.storage=permit->source_->contextLifetime();w.body=permit->source_->originalBodyIdentity();
        }
        if(permit->source_->kind()==PreEntryIntegerSource::Kind::Pool){
            if(permit->pc_==0x1a0da0u){s.countComplete=true;s.initializingContext=&permit->source_->context();s.initializingTask=permit->source_->task();}
            if(permit->pc_==0x1a0da4u)s.tableComplete=true;
            if(permit->pc_==0x1a5b18u&&!s.poolInitialized){s.nextPointerByte=permit->at_+((permit->at_-Table)%16u==3u?13u:1u);if(s.nextPointerByte==Table+Count*16u)s.poolInitialized=true;}
        }
        permit->completed_=true;s.pending.reset();++s.nextWriter;
    }
    static void abandon(const PreEntryControlWriteHandle& permit)noexcept{if(!permit)return;try{std::lock_guard lock(mutex_);auto i=states_.find(&permit->source_->runtime());if(i!=states_.end()&&i->second->pending==permit){invalidate(*i->second,permit->at_,permit->bytes_);i->second->failed=true;i->second->pending.reset();}}catch(...){}}
    static PreEntryControlSnapshotHandle capture(PS2Runtime& rt,R5900Context& ctx,const std::shared_ptr<const void>& storage){
        if(currentRuntime()!=&rt||currentContext()!=&ctx||!ps2ActualGuestExecutionDepth(&rt)||!matchesActualGuestContextStorage(rt,ctx,storage))throw std::runtime_error("Pre-entry snapshot lacks authentic cold EE/context ownership");
        std::lock_guard lock(mutex_);auto& s=exact(rt,rt.memory().getRDRAM());if(s.pending||s.generation->frozen.load(std::memory_order_acquire))throw std::runtime_error("Pre-entry capture is pending or repeated");
        std::vector<CompletedIntegerControl> rows;rows.reserve(s.words.size());
        for(const auto& [address,w]:s.words)if(w.mask==15u&&w.ordinal){
            // Validate existing history; equal bytes never mint missing history.
            uint32_t current;std::memcpy(&current,static_cast<const uint8_t*>(s.generation->ram)+address,4);
            if(current!=w.bits)throw std::runtime_error("Pre-entry control history was overwritten without a completed observed writer");
            rows.push_back(CompletedIntegerControl(address,w.bits,w.pc,w.opcode,w.ordinal,&rt,s.generation->ram,w.task,w.storage,w.body));
        }
        auto capture=PreEntryControlSnapshotHandle(new PreEntryControlSnapshot(s.generation,rt,ctx,s.generation->ram,storage,std::move(rows),s.generation->id,s.nextWriter-1u,s.poolInitialized));
        s.generation->frozen.store(true,std::memory_order_release);return capture;
    }
};
void PreEntryControlSnapshot::requireAuthenticColdOwner(PS2Runtime& rt,R5900Context& ctx,const void* ram,const std::shared_ptr<const void>& storage)const {
    if(!generation_||!generation_->active.load(std::memory_order_acquire)||!generation_->frozen.load(std::memory_order_acquire)||
      generation_->id!=generationId_||generation_->runtime!=&rt||runtime_!=&rt||context_!=&ctx||ram_!=ram||rt.memory().getRDRAM()!=ram||
      storage_.get()!=storage.get()||storage_.owner_before(storage)||storage.owner_before(storage_)||
      !matchesActualGuestContextStorage(rt,ctx,storage)||rt.isStopRequested())throw std::runtime_error("Pre-entry history belongs to another cold Runtime/RAM/context generation");
}
void registerActualPreEntryControlRuntime(PS2Runtime& rt){PreEntryControlJournalCore::registerRuntime(rt);}
void stopActualPreEntryControlRuntime(PS2Runtime& rt)noexcept{PreEntryControlJournalCore::stopRuntime(rt);}
PreEntryControlSnapshotHandle captureActualPreEntryControlsAtCold(PS2Runtime& rt,R5900Context& ctx,const std::shared_ptr<const void>& storage){return PreEntryControlJournalCore::capture(rt,ctx,storage);}
PreEntryControlWriteHandle prepareActualPreEntryControlWrite(PS2Runtime& rt,const void* ram,R5900Context& ctx,uint32_t at,const void* data,uint32_t bytes,const reo_source_instrumentation::InstructionOrigin& origin){return PreEntryControlJournalCore::prepare(rt,ram,ctx,at,data,bytes,origin);}
void completeActualPreEntryControlWrite(const PreEntryControlWriteHandle& permit){PreEntryControlJournalCore::complete(permit);}
void abandonActualPreEntryControlWrite(const PreEntryControlWriteHandle& permit)noexcept{PreEntryControlJournalCore::abandon(permit);}
void invalidateActualPreEntryControlBytes(const void* ram,uint32_t at,uint32_t bytes){PreEntryControlJournalCore::unknown(ram,at,bytes);}
void beforeActualPreEntryRuntimeRamWrite(const void* ram,uint32_t at,const void* data,uint32_t bytes){PreEntryControlJournalCore::runtimeRamWrite(ram,at,data,bytes);}
}
