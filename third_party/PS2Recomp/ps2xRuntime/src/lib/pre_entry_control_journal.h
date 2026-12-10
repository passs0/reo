#pragma once
#include "parent_context_lifecycle.h"
#include "source_instruction_origin.hpp"
#include "ps2_guest_sched.h"
#include <atomic>
#include <functional>
#include <vector>
#include <thread>

namespace reo_parent_natural {
class PoolWriterScope;
class PreEntryQueueSourceScope;
class PreEntryHeapSourceScope;
class PreEntryControlJournalCore;
struct PreEntryIntegerSourceLife {std::atomic<bool> active{true};};
class PreEntryIntegerSource final {
    friend class PoolWriterScope;
    friend class PreEntryQueueSourceScope;
    friend class PreEntryHeapSourceScope;
public:
    enum class Kind:uint8_t {Pool,Queue};
private:
    Kind kind_;PS2Runtime* runtime_;R5900Context* context_;const void* ram_;
    uint32_t entry_,pc_=0,word_=0,parentEntry_;
    PS2Runtime::RecompiledFunction body_,parentBody_;
    int32_t task_;std::thread::id thread_;
    std::shared_ptr<const void> storage_;
    std::shared_ptr<const PreEntryIntegerSourceLife> life_;
    std::function<void()> validateScope_;
    PreEntryIntegerSource(Kind kind,PS2Runtime* runtime,R5900Context* context,uint32_t entry,
      PS2Runtime::RecompiledFunction body,std::shared_ptr<const PreEntryIntegerSourceLife> life,
      std::function<void()> validateScope,uint32_t parentEntry=0,PS2Runtime::RecompiledFunction parentBody=nullptr)
      :kind_(kind),runtime_(runtime),context_(context),ram_(runtime->memory().getRDRAM()),entry_(entry),parentEntry_(parentEntry),
       body_(body),parentBody_(parentBody),task_(ps2_sched::currentThread()),thread_(std::this_thread::get_id()),
       storage_(retainActualGuestContextStorage(*runtime,*context)),life_(std::move(life)),validateScope_(std::move(validateScope)){}
    void at(uint32_t pc,uint32_t word){pc_=pc;word_=word;}
public:
    PreEntryIntegerSource(const PreEntryIntegerSource&)=delete;
    Kind kind()const noexcept{return kind_;}
    PS2Runtime& runtime()const noexcept{return *runtime_;}
    R5900Context& context()const noexcept{return *context_;}
    const void* ramIdentity()const noexcept{return ram_;}
    uint32_t entry()const noexcept{return entry_;}uint32_t pc()const noexcept{return pc_;}uint32_t word()const noexcept{return word_;}
    uint32_t parentEntry()const noexcept{return parentEntry_;}
    PS2Runtime::RecompiledFunction originalBodyIdentity()const noexcept{return body_;}
    PS2Runtime::RecompiledFunction parentBodyIdentity()const noexcept{return parentBody_;}
    int32_t task()const noexcept{return task_;}
    const std::shared_ptr<const void>& contextLifetime()const noexcept{return storage_;}
    void requireCurrent()const;
};
using PreEntryIntegerSourceHandle=std::shared_ptr<const PreEntryIntegerSource>;
inline thread_local PreEntryIntegerSourceHandle actualPreEntryIntegerSource;
inline void PreEntryIntegerSource::requireCurrent()const {
    if(!life_||!life_->active.load(std::memory_order_acquire)||actualPreEntryIntegerSource.get()!=this||
       currentRuntime()!=runtime_||currentContext()!=context_||!ps2ActualGuestExecutionDepth(runtime_)||runtime_->isStopRequested()||
       runtime_->memory().getRDRAM()!=ram_||ps2_sched::currentThread()!=task_||std::this_thread::get_id()!=thread_||
       !matchesActualGuestContextStorage(*runtime_,*context_,storage_)||runtime_->lookupFunction(entry_)!=body_)
        throw std::runtime_error("Pre-entry control source lost its actual body/task/storage/scope");
    if(validateScope_)validateScope_();
    if(kind_==Kind::Queue){uint32_t code=0;
        if(!pc_||pc_>=0x2000000u||context_->pc!=pc_)throw std::runtime_error("Pre-entry queue source lost its exact instruction");
        std::memcpy(&code,static_cast<const uint8_t*>(ram_)+pc_,4);
        if(code!=word_)throw std::runtime_error("Pre-entry queue source opcode differs from compiled original instruction");
    }
}
struct PreEntryControlGeneration;
class CompletedIntegerControl final {
    friend class PreEntryControlJournalCore;
    uint32_t address_,bits_,pc_,word_;uint64_t ordinal_;
    PS2Runtime* runtime_;const void* ram_;int32_t task_;
    std::shared_ptr<const void> storage_;PS2Runtime::RecompiledFunction body_;
    CompletedIntegerControl(uint32_t address,uint32_t bits,uint32_t pc,uint32_t word,uint64_t ordinal,
      PS2Runtime* runtime,const void* ram,int32_t task,std::shared_ptr<const void> storage,PS2Runtime::RecompiledFunction body)
      :address_(address),bits_(bits),pc_(pc),word_(word),ordinal_(ordinal),runtime_(runtime),ram_(ram),task_(task),storage_(std::move(storage)),body_(body){}
public:
    uint32_t address()const noexcept{return address_;}uint32_t bits()const noexcept{return bits_;}
    uint32_t pc()const noexcept{return pc_;}uint32_t word()const noexcept{return word_;}
    uint64_t writerOrdinal()const noexcept{return ordinal_;}
    PS2Runtime& runtime()const noexcept{return *runtime_;}const void* ramIdentity()const noexcept{return ram_;}
    int32_t task()const noexcept{return task_;}const std::shared_ptr<const void>& contextLifetime()const noexcept{return storage_;}
    PS2Runtime::RecompiledFunction originalBodyIdentity()const noexcept{return body_;}
};
class PreEntryControlSnapshot final {
    friend class PreEntryControlJournalCore;
    std::shared_ptr<const PreEntryControlGeneration> generation_;
    PS2Runtime* runtime_;R5900Context* context_;const void* ram_;
    std::shared_ptr<const void> storage_;std::vector<CompletedIntegerControl> rows_;
    uint64_t generationId_,lastWriter_;bool poolInitialized_;
    PreEntryControlSnapshot(std::shared_ptr<const PreEntryControlGeneration> generation,PS2Runtime& runtime,
      R5900Context& context,const void* ram,std::shared_ptr<const void> storage,std::vector<CompletedIntegerControl> rows,
      uint64_t generationId,uint64_t lastWriter,bool poolInitialized)
      :generation_(std::move(generation)),runtime_(&runtime),context_(&context),ram_(ram),storage_(std::move(storage)),rows_(std::move(rows)),
       generationId_(generationId),lastWriter_(lastWriter),poolInitialized_(poolInitialized){}
public:
    PreEntryControlSnapshot(const PreEntryControlSnapshot&)=delete;
    const std::vector<CompletedIntegerControl>& rows()const noexcept{return rows_;}
    uint64_t runtimeGeneration()const noexcept{return generationId_;}
    uint64_t lastWriterOrdinal()const noexcept{return lastWriter_;}
    bool poolInitializationCompleted()const noexcept{return poolInitialized_;}
    void requireAuthenticColdOwner(PS2Runtime&,R5900Context&,const void*,const std::shared_ptr<const void>&)const;
};
using PreEntryControlSnapshotHandle=std::shared_ptr<const PreEntryControlSnapshot>;
class PreEntryControlWrite;
using PreEntryControlWriteHandle=std::shared_ptr<const PreEntryControlWrite>;
void registerActualPreEntryControlRuntime(PS2Runtime&);
void stopActualPreEntryControlRuntime(PS2Runtime&)noexcept;
PreEntryControlSnapshotHandle captureActualPreEntryControlsAtCold(PS2Runtime&,R5900Context&,const std::shared_ptr<const void>&);
PreEntryControlWriteHandle prepareActualPreEntryControlWrite(PS2Runtime&,const void*,R5900Context&,uint32_t,const void*,uint32_t,
                                                           const reo_source_instrumentation::InstructionOrigin&);
void completeActualPreEntryControlWrite(const PreEntryControlWriteHandle&);
void abandonActualPreEntryControlWrite(const PreEntryControlWriteHandle&)noexcept;
void invalidateActualPreEntryControlBytes(const void*,uint32_t,uint32_t);
void beforeActualPreEntryRuntimeRamWrite(const void*,uint32_t,const void*,uint32_t);
}
