#pragma once
// Private command ABI shared by runtime and the same-Device backend adapter.
// Raw upload/GS command metadata only. No CPU vertex, light or clip arithmetic.
#include <array>
#include "ordered_stream_hints.h"
#include "opaque_lease_upload.hpp"
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <vector>
#include <functional>

namespace reo_parent_natural {class ControlTarget;class ColdEntry;}
// Global (interpreter ABI) forward declaration used by the replay recorders.
struct VU1State;
namespace reo_resident_live {
constexpr uint32_t CodeBytes=16384,DataBytes=16384,StateBytes=632;
constexpr uint32_t MaxOperations=4096,MaxBatchBytes=1u<<20,MaxLaunches=2048;
enum class Kind:uint8_t {Control,Unpack,DataWrite,ControlByteWrite,Launch,OpaqueLeaseUnpack};
enum class Barrier:uint8_t {DmaComplete,VifFlush,GuestRead,Reset,Stop};
struct ColdBank {
    std::array<uint8_t,StateBytes> state{};
    std::array<uint8_t,DataBytes> data{};
    std::array<uint32_t,4> row{},column{};
    uint32_t cycle=0,mode=0,mask=0,reserved=0;
};
// Explicit synchronous CPU<->GPU ownership handoff. Unlike ColdBank (the boot
// snapshot captured by bindCold), this carries the CURRENT architectural VU
// state/data/controls at the moment of a CPU->GPU import or a GPU->CPU export.
// It is never a boot snapshot and never reinitializes an existing bank through
// the cold() path; the owner applies it as a distinct, epoch/generation-checked
// operation.
struct Handoff {
    uint64_t epoch=0,bankGeneration=0;        // owner verifies against its live bank identity
    std::array<uint8_t,StateBytes> state{};   // vf/vi/acc/q/p/i/pc/mac/clip/status/ebit/itop/xitop
    std::array<uint8_t,DataBytes> data{};     // full VU data bank
    std::array<uint32_t,4> row{},column{};    // VIF ROW/COL
    uint32_t cycle=0,mode=0,mask=0;
};
struct Program {
    std::array<uint8_t,CodeBytes> exactImage{};
    std::vector<uint32_t> startPCs;
    uint64_t bindingId=0;
    bool canResume=false;
    // True only for pinned kernels proving source equality before commit.
    bool literalSourcePreserved=false;
    bool entryZeroHasNoEvent=false,variableOutputCount=false;
    uint32_t inputTagOffsetFromTop=1;
    bool completeSetup=false,completeGeometry=false,completeClipping=false;
    bool completeCarry=false,orderedEffects=false,exactTermination=false;
    // Explicit per-program GPU launch admission. Empty/disabled preserves the
    // record-only CPU fallback for that image. admittedFreshPCs lists exactly
    // the fresh entry PCs with genuine RETAINED-COLD DEVICE parity evidence
    // against an independent gold; it is always a subset of startPCs and never
    // claims MSCNT continuation unless canResume is separately proven.
    std::vector<uint32_t> admittedFreshPCs;
    bool gpuAdmitted=false;
    bool complete()const noexcept {
        return bindingId && !startPCs.empty() && completeSetup && completeGeometry &&
            completeClipping && completeCarry && orderedEffects && exactTermination;
    }
    bool accepts(uint32_t pc,bool resume)const noexcept {
        if(!complete())return false;
        if(resume)return canResume;
        if((pc&7u)||pc>=CodeBytes)return false;
        for(const auto value:startPCs)if(value==pc)return true;
        return false;
    }
    // Admission decision for an actual GPU launch. Separate from accepts():
    // completeness describes registry coverage, NOT bank ownership or the
    // per-image launch evidence. A fresh launch must hit a device-proven
    // admittedFreshPCs entry; a resume (MSCNT) launch requires canResume,
    // which the packager may only assert with same-bank device continuation
    // parity and which uses the GPU-resident continuation PC/vf0, never the
    // stale CPU interpreter PC.
    bool admitsGpu(uint32_t pc,bool resume)const noexcept {
        if(!gpuAdmitted)return false;
        if(resume)return canResume;
        for(const auto value:admittedFreshPCs)if(value==pc)return true;
        return false;
    }
};
struct LiteralEffect {
    // Verified literal input command metadata; geometry remains GPU-resident.
    enum class Type:uint8_t {None,Strip,MaterialAD};
    Type type=Type::None;
    uint32_t vertexCapacity=0;
    std::array<uint32_t,32> echo{};
};
struct Operation {
    Kind kind=Kind::Control;
    uint32_t command=0,latchedTops=0,controlByte=0;
    std::vector<uint8_t> payload;
    std::shared_ptr<const OpaqueLeaseUpload> opaqueLease;
    std::shared_ptr<const Program> program;
    uint64_t ordinal=0,codeGeneration=0;
    uint32_t startPC=0,maxPairs=65536,top=0,itop=0;
    bool resume=false;
    std::shared_ptr<const OrderedStreamHint> orderedStream;
    LiteralEffect effect{};
};
struct Batch {
    uint64_t epoch=0,bankGeneration=0;
    std::shared_ptr<const ColdBank> cold;
    std::vector<Operation> operations;
    uint32_t payloadBytes=0;
};
struct Retired {
    uint64_t epoch=0,bankGeneration=0,ordinal=0;
    uint32_t actualPairs=0,eventCount=0,status=0;
    bool ended=false,exhausted=false;
};
// Retained PRE-LAUNCH snapshot of a launch the whole-owner verifier refused.
// The owner captures the exact device state/data banks BEFORE every kernel
// dispatch with a device-side copy (part of the recorded launch command, not a
// post-failure read of the mutated live bank) and retains the per-job push and
// literal-effect metadata at enqueue time. Recovery replays the refused
// launch's program body on CPU from this snapshot exactly once per session.
// Because the certified wrapper only commits state/data/events on full success,
// any wrapper refusal (statuses 20..24 below) leaves no committed graphics
// effect, which is the second recovery precondition.
struct RetainedLaunchFailure {
    bool available=false;
    uint64_t ordinal=0;
    uint32_t status=0;
    uint32_t push[8]{};                        // entryPC,maxPairs,top,itop,operation,capacity,0,0
    std::array<uint32_t,32> echo{};            // validated literal effect contract words
    std::array<uint8_t,StateBytes> state{};    // retained pre-dispatch state bank
    std::array<uint8_t,DataBytes> data{};      // retained pre-dispatch data bank
    std::array<uint8_t,48> controls{};         // retained pre-dispatch VIF controls: ROW[16] COL[16] cycle[4] mode[4] mask[4] pad[4]
    uint64_t bindingId=0;                      // program bindingId for exact-image verification
    uint64_t imageDigest=0;                    // FNV-1a 64 of certified exactImage (captureDigest) for strict replay binding
};
// CPU replay diagnostic, armed only around an exact-once verifier-rejection
// replay. Fields mirror the certified kernel's observable refusal envelope:
// executed pairs, run termination reason and the bounded XGKICK chain metrics
// the kernel's emitOrderedXg enforces (<=256 tags, <=16KiB total, EOP end).
struct ReplayLaunchDiagnostic {
    bool armed=false;
    uint32_t executed=0,finalPC=0,kicks=0;
    bool ended=false,exhausted=false,boundsStop=false;
    struct Kick { uint32_t sourceVi=0,firstAddr=0,totalBytes=0,tags=0; bool done=false; };
    Kick kick[8]{};
};
void armReplayCapture();
void sampleReplayCapture(ReplayLaunchDiagnostic& out);
// Recorder hooks called from the VU interpreter (ps2_vu1.cpp). All no-ops
// unless a replay capture is armed by the verifier-rejection recovery.
void recordReplayKick(uint32_t is,uint32_t vi,uint32_t addr,uint32_t totalBytes,uint32_t tags,bool done);
void recordReplayFinish(uint32_t cycles,uint32_t maxCycles,const VU1State& state,bool ended,bool bounds);

inline void validate(const Batch& batch) {
    if(!batch.epoch || !batch.bankGeneration || batch.operations.empty() ||
       batch.operations.size()>MaxOperations || batch.payloadBytes>MaxBatchBytes)
        throw std::invalid_argument("Invalid resident VIF batch envelope");
    uint64_t total=0,lastOrdinal=0;uint32_t launches=0;
    std::vector<const OpaqueLeaseUpload*> leaseTokens;
    for(const auto& op:batch.operations) {
        if(op.kind!=Kind::OpaqueLeaseUnpack&&op.opaqueLease)
            throw std::invalid_argument("Opaque token attached to a nonlease operation");
        total+=op.payload.size();
        if(total>MaxBatchBytes)throw std::invalid_argument("Resident VIF payload limit");
        if(op.kind==Kind::Control) {
            const bool vector=(op.controlByte==0 || op.controlByte==16) && op.payload.size()==16;
            const bool scalar=op.controlByte<=40 && !(op.controlByte&3u) && op.payload.size()==4;
            if(!vector&&!scalar)throw std::invalid_argument("Invalid GPU VIF control write");
        } else if(op.kind==Kind::Unpack) {
            const uint32_t opcode=(op.command>>24)&127u;
            if((opcode&96u)!=96u || ((opcode&3u)==3u && ((opcode>>2)&3u)!=3u) ||
               op.payload.empty() || op.payload.size()>4096 || (op.payload.size()&3u) || op.latchedTops>1023)
                throw std::invalid_argument("Invalid complete raw UNPACK");
        } else if(op.kind==Kind::OpaqueLeaseUnpack) {
            if(!op.opaqueLease||!op.payload.empty()||op.program||op.orderedStream||op.ordinal||op.codeGeneration||op.resume||
               op.controlByte||op.effect.type!=LiteralEffect::Type::None)
                throw std::invalid_argument("Opaque UNPACK requires an owner token and no raw payload/launch metadata");
            const auto& s=op.opaqueLease->stamp();
            if(!validLeaseUploadStamp(s)||s.command!=op.command||s.tops!=op.latchedTops||s.epoch!=batch.epoch||s.bankGeneration!=batch.bankGeneration)
                throw std::invalid_argument("Opaque UNPACK envelope does not match batch/command identity");
            for(const auto* token:leaseTokens)if(token==op.opaqueLease.get())throw std::invalid_argument("Repeated opaque UNPACK in one batch");
            leaseTokens.push_back(op.opaqueLease.get());
        } else if(op.kind==Kind::DataWrite) {
            if(op.payload.empty() || op.payload.size()>4096 || op.controlByte>=DataBytes || op.payload.size()>DataBytes-op.controlByte)
                throw std::invalid_argument("Invalid ordered raw VU byte write");
        } else if(op.kind==Kind::ControlByteWrite) {
            if(op.payload.empty() || op.payload.size()>4 || op.controlByte>=32 || op.payload.size()>32-op.controlByte)
                throw std::invalid_argument("Invalid ordered ROW/COL byte write");
        } else if(op.kind==Kind::Launch) {
            if(!op.program || !op.program->accepts(op.startPC,op.resume) || !op.ordinal ||
               op.ordinal<=lastOrdinal || op.maxPairs!=65536 || op.top>1023 || op.itop>1023 ||
               !op.payload.empty() || ++launches>MaxLaunches)
                throw std::invalid_argument("Incomplete or unordered resident semantic launch");
            lastOrdinal=op.ordinal;
        } else throw std::invalid_argument("Unknown resident VIF operation");
    }
    if(total!=batch.payloadBytes)throw std::invalid_argument("Incorrect resident VIF payload accounting");
}
// Implemented only inside the accelerated GS owner. A retire call must perform
// a genuine device/fence wait and inspect completion metadata, never vertices.
class SemanticOwner {
public:
    virtual ~SemanticOwner()=default;
    virtual bool authenticFirstEntryRequested()const noexcept{return false;}
    virtual void enrollFirstGraphicsEntry(const std::shared_ptr<const reo_parent_natural::ColdEntry>&){throw std::runtime_error("Owner has no authentic first-entry enrollment");}
    virtual void parentControl(const std::function<void(reo_parent_natural::ControlTarget&)>&) {throw std::runtime_error("Owner has no connected parent control target");}
    virtual void enqueue(const Batch&)=0;
    virtual std::vector<Retired> retire(Barrier,uint64_t epoch,uint64_t bankGeneration)=0;
    virtual void readData(uint32_t offset,uint8_t* destination,uint32_t bytes)=0;
    virtual void readControls(uint32_t offset,uint8_t* destination,uint32_t bytes)=0;
    virtual void guardPublishedEffects()=0;
    // Genuine synchronous CPU->GPU handoff: the runtime imports the current CPU
    // VU state/data/controls into the GPU bank immediately before an admitted
    // GPU launch. Distinct from cold(): it never reinitializes an existing bank
    // from the boot snapshot, and it is checked against the live epoch/bank
    // generation. Must not be called while semantic work is unretired.
    virtual void importHandoff(const Handoff&)=0;

    // Retained PRE-LAUNCH snapshot readback for verifier-rejection recovery.
    // Default: no retention (recovery reports the failure and stops cleanly).
    // The owner fills `out` with one retained record per refused ordinal it
    // parked on (pre-publication wrapper refusal, statuses 20..24), ordered by
    // ordinal, and consumes each retention exactly once.
    virtual void retainFailedLaunch(std::vector<RetainedLaunchFailure>&) {
        throw std::runtime_error("Owner retains no pre-launch snapshot for verifier-rejection recovery");
    }

    // Genuine synchronous GPU->CPU handoff: read the current GPU architectural
    // state/data/controls back (a real device fence wait, never a stale shadow).
    // The runtime restores the CPU interpreter/VIF from this before a CPU
    // fallback launch. Must not be called while semantic work is unretired.
    virtual void exportHandoff(Handoff&)=0;
    // GS-only RESET changes render state/epoch, not VU registers or data.
    // All previous tickets must first retire at an actual guest barrier.
    virtual void prepareGsReset(uint64_t newEpoch)=0;
    virtual void drainBeforeEpochReset()=0;
};
} // namespace reo_resident_live
