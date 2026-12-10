#pragma once
#include "pre_entry_control_journal.h"
#include "parent_first_entry.h"
#include <optional>
void sub_0019F550_0x19f550(uint8_t*,R5900Context*,PS2Runtime*);
void sub_0018CE30_0x18ce30(uint8_t*,R5900Context*,PS2Runtime*);
void sub_0018D470_0x18d470(uint8_t*,R5900Context*,PS2Runtime*);
void sub_00124E50_0x124e50(uint8_t*,R5900Context*,PS2Runtime*);
namespace reo_parent_natural {
class PreEntryQueueSourceScope final {
    friend void ::sub_00124E50_0x124e50(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ::sub_0019F550_0x19f550(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ::sub_0018CE30_0x18ce30(uint8_t*,R5900Context*,PS2Runtime*);
    friend void ::sub_0018D470_0x18d470(uint8_t*,R5900Context*,PS2Runtime*);
    std::optional<AccessScope> actualSourceEntry_;
    reo_source_instrumentation::InstructionOrigin priorOrigin_=reo_source_instrumentation::actualInstructionOrigin;
    PreEntryIntegerSourceHandle prior_;std::shared_ptr<PreEntryIntegerSource> source_;
    std::shared_ptr<PreEntryIntegerSourceLife> life_;
    uint32_t entry_;PS2Runtime::RecompiledFunction body_;PS2Runtime* runtime_;R5900Context* context_;
    uint32_t pc_=0,word_=0;
    PreEntryQueueSourceScope(PS2Runtime* runtime,R5900Context* context,uint32_t entry,PS2Runtime::RecompiledFunction body)
      :prior_(actualPreEntryIntegerSource),entry_(entry),body_(body),runtime_(runtime),context_(context){
        if(!actualFirstEntryEnrollmentRequested())return;
        if(!runtime||!context||!body||runtime->lookupFunction(entry)!=body)throw std::invalid_argument("Queue journal lacks exact registered original initializer body");
        actualSourceEntry_.emplace(runtime,context);
        life_=std::make_shared<PreEntryIntegerSourceLife>();
        source_=std::shared_ptr<PreEntryIntegerSource>(new PreEntryIntegerSource(PreEntryIntegerSource::Kind::Queue,runtime,context,entry,body,life_,[this]{requireSource();}));
        actualPreEntryIntegerSource=source_;
    }
    void requireSource()const {
        if(!life_->active.load(std::memory_order_acquire)||actualPreEntryIntegerSource!=source_||context_->pc!=pc_||!knownSite(entry_,pc_,word_))throw std::invalid_argument("Queue control source is outside exact original store lifetime");
        const uint32_t op=word_>>26u,base=(word_>>21u)&31u;uint32_t raw=0;if(base)std::memcpy(&raw,&context_->r[base],4u);
        const uint32_t address=(raw+uint32_t(int32_t(int16_t(word_))))&PS2_RAM_MASK;
        bool exact=false;
        if(entry_==0x19f550u)exact=pc_==0x19f5d4u&&address==0x29f6f0u;
        if(entry_==0x18ce30u){uint32_t queue=0;std::memcpy(&queue,&context_->r[20],4u);exact=queue==0x29f6f0u&&address>=0x29f6f4u&&address<=0x29f720u&&!(address&3u);}
        if(entry_==0x18d470u)exact=address==0x29f724u||address==0x29f728u||address==0x29fdb4u||address==0x29f71cu||address==0x29f720u||address==0x294148u||address==0x294150u||address==0x294158u;
        if(entry_==0x124e50u){uint32_t pointer=0;std::memcpy(&pointer,&context_->r[4],4u);exact=!(pointer&3u)&&pointer<PS2_RAM_SIZE-0x87u&&address==pointer+(pc_==0x124e50u?0x84u:0x80u);}
        if(!exact||(op!=0x2bu&&op!=0x3fu))throw std::invalid_argument("Queue original store is outside its fixed control destination catalogue");
    }
    static bool knownSite(uint32_t entry,uint32_t pc,uint32_t word)noexcept {
        if(entry==0x19f550u&&pc==0x19f5d4u&&word==0xac22f6f0u)return true;
        if(entry==0x18ce30u&&pc==0x18ce5cu&&word==0xac850004u)return true;
        if(entry==0x18ce30u&&pc==0x18ce74u&&word==0xae02000cu)return true;
        if(entry==0x18ce30u&&pc==0x18ce7cu&&word==0xae000014u)return true;
        if(entry==0x18ce30u&&pc==0x18ce84u&&word==0xae00001cu)return true;
        if(entry==0x18ce30u&&pc==0x18ce8cu&&word==0xae000024u)return true;
        if(entry==0x18ce30u&&pc==0x18cea0u&&word==0xae820008u)return true;
        if(entry==0x18ce30u&&pc==0x18cea4u&&word==0xae800030u)return true;
        if(entry==0x18d470u&&pc==0x18d494u&&word==0xac20f724u)return true;
        if(entry==0x18d470u&&pc==0x18d49cu&&word==0xac20f728u)return true;
        if(entry==0x18d470u&&pc==0x18d4b8u&&word==0xac24fdb4u)return true;
        if(entry==0x18d470u&&pc==0x18d514u&&word==0xae50002cu)return true;
        if(entry==0x18d470u&&pc==0x18d5a4u&&word==0xac254148u)return true;
        if(entry==0x18d470u&&pc==0x18d5b0u&&word==0xac254150u)return true;
        if(entry==0x18d470u&&pc==0x18d5c8u&&word==0xfc234158u)return true;
        if(entry==0x18d470u&&pc==0x18d5f8u&&word==0xae470030u)return true;
        if(entry==0x124e50u&&((pc==0x124e50u&&word==0xac860084u)||(pc==0x124e58u&&word==0xac850080u)))return true;
        return false;
    }
public:
    PreEntryQueueSourceScope(const PreEntryQueueSourceScope&)=delete;
    ~PreEntryQueueSourceScope(){if(life_)life_->active.store(false,std::memory_order_release);if(source_){actualPreEntryIntegerSource=prior_;reo_source_instrumentation::actualInstructionOrigin=priorOrigin_;}}
    void at(uint32_t pc,uint32_t word){if(!source_)return;pc_=pc;word_=word;reo_source_instrumentation::actualInstructionOrigin=reo_source_instrumentation::classifyInstruction(pc,word);source_->at(pc,word);source_->requireCurrent();}
};
}
