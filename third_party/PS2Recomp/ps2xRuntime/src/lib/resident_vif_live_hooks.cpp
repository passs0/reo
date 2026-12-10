#include "resident_vif_live_hooks.h"
#include "async_vif1.h"
#include "resident_wait_integration.h"
#include "ps2_runtime.h"
#include "parent_first_entry.h"
#include <deque>
#include <unordered_set>
extern uint32_t ps2IoRegLockDepth()noexcept;
#include "resident_gif_sidecar.h"
#include "literal_command_provenance.h"
#include "ordered_stream_policy.h"
#include "runtime/ps2_memory.h"
#include "runtime/ps2_gif_arbiter.h"
#include "runtime/ps2_vu1.h"
#include <cstdlib>
#include <cstdio>
#include <mutex>
#include <atomic>
#include <chrono>
#include <algorithm>
#include <unordered_map>
#if defined(__linux__)
#include <execinfo.h>
#include <dlfcn.h>
#endif

namespace reo_resident_live {
namespace {
bool waitRequested();
bool asyncRequested();
bool fixtureRequested();
std::unordered_map<PS2Memory*,PS2Runtime*> waitRuntimes;
WaitFixtureBackend waitFixture;
struct WaitReceipt {
    uint64_t cut=0,epoch=0,generation=0;
    std::vector<uint64_t> expected;
    std::shared_ptr<BackendRetirementRequest> request;
    bool committed=false;
};
struct Session {
    std::recursive_mutex mutex;
    PS2Memory* memory=nullptr;GifArbiter* arbiter=nullptr;
    std::shared_ptr<const Registry> registry;
    std::shared_ptr<const ColdBank> cold;
    std::shared_ptr<const Program> resumeProgram;
    std::shared_ptr<Batch> pending;
    std::unique_ptr<LiteralCommands> literalCommands;
    uint64_t epoch=0,bankGeneration=1,codeGeneration=1,nextOrdinal=1,retiredOrdinal=0;
    uint64_t matchedCodeGeneration=0;
    std::shared_ptr<const Program> matchedProgram;
    bool authoritative=false,coldSent=false,failed=false;
    bool unsealedBankWork=false,firstEntryPending=false;
    // Verifier-rejection CPU replay exactly-once latch, per ordinal: after the
    // first recovered rejection the session never attempts GPU geometry again
    // in this epoch (park), and each refused ordinal's body replays at most
    // once. A repeated refused ordinal (or a second refusal outside the
    // refused-tail sequence) is a strict fatal stop.
    bool verifierReplayUsed=false;
    std::vector<uint64_t> replayedRecoveryOrdinals;
    PS2Runtime* waitRuntime=nullptr;
    uint64_t nextWaitCut=1,committedWaitCut=0;
    std::deque<std::shared_ptr<WaitReceipt>> waitReceipts;
    std::vector<std::pair<uint64_t,std::function<void()>>> waitPublications;
    std::vector<uint64_t> submittedOrdinals;
};
std::mutex sessionsMutex;
std::unordered_map<PS2Memory*,std::shared_ptr<Session>> sessions;
std::shared_ptr<const Registry> registration;
// DIAGNOSTIC (remove after the incremental divergence is proven closed): bounded
// record-path tracing. One line per 16th event, only in record-only CPU mode,
// never in full-GPU mode. Tags record flushes, UNPACK batches, limit rotations
// and barriers so the resident-on versus resident-off DMA divergence is
// observable from the existing stderr log without per-instruction logging.
uint64_t traceEventIndex()noexcept{static std::atomic<uint64_t> shared{0};return shared.fetch_add(1,std::memory_order_relaxed);}
void traceIncremental(const Session& session,const char* what,uint32_t a,uint32_t b,uint32_t c,bool force=false)noexcept {
    if(session.registry->complete())return;
    const uint64_t counter=traceEventIndex();
    if(!force && counter%16u)return;
    std::fprintf(stderr,"[GPU-INC-TRACE] %s a=%u b=%u c=%u total=%llu\n",
        what,a,b,c,static_cast<unsigned long long>(counter));
}
// Mixed-execution demonstration counters (monotonic, process-wide).
std::atomic<uint64_t> s_residentGpuLaunches{0};
std::atomic<uint64_t> s_residentFallbackWithRestore{0};
std::atomic<uint64_t> s_residentOwnershipTransitions{0};
// Verifier-rejection recovery (strict exactly-once CPU replay). Set when the
// certified whole-owner verifier refused a launch and the runtime replayed the
// refused program body on CPU from the owner's retained PRE-LAUNCH snapshot;
// launch admission observes it and keeps the session CPU-owned for the rest of
// the GS epoch (the sticky verifier is terminal until a genuine GS reset,
// whose prepareGsReset owner path re-arms future admissions).
std::atomic<bool> s_residentOwnerParked{false};
std::atomic<uint32_t> s_residentOwnerParkStatus{0};
std::atomic<uint64_t> s_residentOwnerParkOrdinal{0};
// CPU replay diagnostic store (armed only around an exactly-once recovery
// replay on the guest thread; arm/record/sample are therefore same-thread).
struct ReplayCaptureStore {
    std::atomic<bool> armed{false};
    bool finalized=false;
    ReplayLaunchDiagnostic diag{};
};
ReplayCaptureStore s_residentReplayCapture;
// FNV-1a 64 over raw bytes, for bounded rejection-capture digests only
// (identity pinning for evidence, never a certification claim).
uint64_t captureDigest(const uint8_t* data,size_t bytes) noexcept {
    uint64_t hash=0xcbf29ce484222325ull;
    for(size_t i=0;i<bytes;++i){hash^=data[i];hash*=0x100000001b3ull;}
    return hash;
}
// ---------------------------------------------------------------------------
// Verifier-rejection capture + EXACTLY-ONCE CPU replay recovery.
//
// A certified whole-owner kernel refusal (statuses 20..24 write their status
// before any state/data/event commit and never publish an effect; the strip
// is sticky-gated, so a refused launch commits no graphics) is recovered by
// replaying the refused program body on CPU, exactly once per session, from
// the owner's retained PRE-LAUNCH snapshot (the device-side bank copy recorded
// ahead of the refused dispatch). Everything captured here is what the
// protocol requires for the rejection evidence: the image identity, the
// entry/continuation PC, the input-state digest, the literal-effect metadata
// and the decoded rejection reason. Any refusal that does not meet the
// recovery preconditions is a strict fatal stop (report and stop cleanly).
// ---------------------------------------------------------------------------
[[noreturn]] void failVerifierRejection(Session& session,const char* reason,const char* detail) {
    session.failed=true; // Guest CPU geometry fallback stays forbidden; stop cleanly.
    throw std::runtime_error(std::string(reason)+": "+detail);
}
// Literal-source refusal decoder (status 24 at the digest-pinned wrapper:
// forced-post-v4/vu_5273fa3e9893.comp lines 17/21 -> aot_common.glsl
// verifyLiteralSourcePreservation). The kernel required
// work[((top+1+q)&1023)*4+lane] == its echo qwords on the DEVICE bank at
// dispatch (kind 1: 1 qword, kind 2: 7 qwords; kind 0: no provenance event).
// Reproduce that comparison on the retained PRE-LAUNCH device snapshot (which
// already contains this job's recorded uploads) so the log carries the actual
// expected/actual values instead of a guessed refusal reason.
//
// Echo layout: words 0..3 = kindCountFlags (x=kind, y=flags, z+w reserved);
// qwords [0..6] each are uvec4 => start at word 4 + (q*4), span lanes 0..3.
// The runtime contract padding differs from the rect literal lattice note: only
// the qword words are comparable; the header's kindCountFlags is metadata
// (NOT read by the shader as a data word).
void captureLiteralSourceCheck(const RetainedLaunchFailure& retained,uint32_t status) {
    // Only emit this capture for status 24 (= literal-source refusal); for
    // status 21 the wrapper refused for a kernel-execution reason and the
    // literal-source comparison is incidental, not the cause. Decoupling the
    // capture from the status prevents misleading cross-references.
    if(status!=24u) return;
    const uint32_t kind=retained.echo[0];
    const uint32_t flags=retained.echo[1];
    if(kind!=1u && kind!=2u) {
        std::fprintf(stderr,"[GPU-REJECT] literal-source check: echo kind=%u flags=0x%08x has no qword contract (kind 0 = no provenance event)\n",kind,flags);
        return;
    }
    const uint32_t count=kind==1u?1u:7u;
    const uint32_t top=retained.push[2]&1023u;
    bool matched=true;
    for(uint32_t q=0;q<count;++q) {
        const uint32_t offset=((top+1u+q)&1023u)*4u;
        for(uint32_t lane=0;lane<4u;++lane) {
            uint32_t actual=0;
            std::memcpy(&actual,retained.data.data()+(offset+lane)*4u,4);
            // Qword q starts at echo word 4 + q*4 (skip the kindCountFlags
            // header uvec4). This is what the wrapper shader reads via
            // echoCommand.qwords[q][lane].
            const uint32_t expected=retained.echo[4u+q*4u+lane];
            if(actual!=expected) {
                std::fprintf(stderr,
                    "[GPU-REJECT] literal-source mismatch q=%u/%u lane=%u bankWordOffset=%u top=0x%x expected=%08x actual=%08x (first mismatch; wrapper checks qwords 0..%u)\n",
                    q,count-1u,lane,offset+lane,top,expected,actual,count-1u);
                matched=false;q=count;break;
            }
        }
    }
    if(matched)
        std::fprintf(stderr,"[GPU-REJECT] literal-source contract MATCHES on the retained pre-dispatch snapshot (qwords 0..%u at top=0x%x) — the refusal came from the kernel's post-run re-verification or a device-only delta\n",
            count-1u,top);
}
// Optional, env-gated: dump the FULL retained input (state, data, controls,
// echo contract and push envelope) of the FIRST refused launch of a session
// to disk for offline reproduction. REO_RETAINED_DUMP_DIR names the directory;
// only writes if the directory exists and the first refused record is
// available (status ∈ 20..24). Bounded: exactly one dump per process startup.
std::atomic<bool> s_retainedDumpConsumed{false};
void captureRetainedDumpIfRequested(const RetainedLaunchFailure& r,uint32_t status) {
    if(s_retainedDumpConsumed.load(std::memory_order_acquire))return;
    const char* dir=std::getenv("REO_RETAINED_DUMP_DIR");
    if(!dir || !*dir)return;
    char path[512];
    std::snprintf(path,sizeof(path),"%s/retained_ordinal_%llu_status_0x%02x.bin",dir,
        static_cast<unsigned long long>(r.ordinal),status&0xffu);
    FILE* f=std::fopen(path,"wb");
    if(!f)return;
    // Layout: push[8] (32B) | echo[32] (128B) | controls[48] (48B, padded) |
    // state[StateBytes] | data[DataBytes]. Header is implied by file size.
    std::fwrite(r.push,4,8,f);
    std::fwrite(r.echo.data(),4,32,f);
    std::fwrite(r.controls.data(),1,48,f);
    std::fwrite(r.state.data(),1,StateBytes,f);
    std::fwrite(r.data.data(),1,DataBytes,f);
    std::fclose(f);
    std::fprintf(stderr,"[GPU-RETAINED-DUMP] wrote %llu bytes to %s (ordinal=%llu status=0x%02x consumed=true)\n",
        static_cast<unsigned long long>(32u+128u+48u+StateBytes+DataBytes),path,
        static_cast<unsigned long long>(r.ordinal),status&0xffu);
    s_retainedDumpConsumed.store(true,std::memory_order_release);
}
void replayVerifierRejection(Session& session,const std::vector<uint64_t>& expected,
    const std::vector<uint64_t>& refusedOrdinals,const std::vector<uint32_t>& refusedStatuses) {
    if(refusedOrdinals.empty()||refusedOrdinals.size()!=refusedStatuses.size())
        failVerifierRejection(session,"Resident verifier rejection refused-tail envelope invalid",
            "empty or mismatched refused-ordinal/status lists");
    const uint64_t firstOrdinal=refusedOrdinals.front();
    const uint32_t status=refusedStatuses.front();
    for(size_t i=0;i<refusedOrdinals.size();++i) {
        if(refusedStatuses[i]<20u||refusedStatuses[i]>24u)
            failVerifierRejection(session,"Resident verifier rejection is not a pre-publication wrapper refusal",
                "an effect validator/expansion/expansion status (or a sticky fold) may already carry committed graphics");
        if(std::find(session.replayedRecoveryOrdinals.begin(),session.replayedRecoveryOrdinals.end(),
                     refusedOrdinals[i])!=session.replayedRecoveryOrdinals.end())
            failVerifierRejection(session,"Resident verifier rejection replay attempted twice for one ordinal",
                "each refused ordinal's program body may replay exactly once per epoch");
    }
    std::vector<RetainedLaunchFailure> retained;
    if(!fixtureRequested()) {
        try {retainFailedLaunchBackend(retained);}
        catch(const std::exception& error) {
            std::fprintf(stderr,"[GPU-REJECT] ordinal=%llu status=0x%08x retained-tail readback refused: %s\n",
                static_cast<unsigned long long>(firstOrdinal),status,error.what());
        }
    }
    // Mandated rejection capture. The retained records carry each launch's
    // push (entry/maxPairs/top/itop/operation/capacity), the validated
    // literal-effect contract words, the launch-time VIF controls and the
    // exact-image binding recorded at enqueue.
    const auto* program=session.matchedProgram?session.matchedProgram.get():
        session.resumeProgram.get();
    const uint64_t imageDigest=program?captureDigest(program->exactImage.data(),program->exactImage.size()):0u;
    char park[16]{};std::snprintf(park,sizeof(park),"0x%08x",status);
    if(retained.empty())
        failVerifierRejection(session,"Resident verifier rejection has no retained pre-launch snapshot",
            "replay requires the owner's retained PRE-LAUNCH captures, not a post-failure export");
    if(!session.waitRuntime)
        failVerifierRejection(session,"Resident verifier rejection has no bound guest runtime",
            "the CPU replay path needs the live interpreter owner");
    // The retained tail must cover EVERY refused ordinal of this receipt, in
    // order: a single replay may not stand in for later refused launches. Any
    // refused ordinal without a retained PRE-LAUNCH capture stops cleanly
    // (never marked recovered).
    std::vector<const RetainedLaunchFailure*> ordered;
    ordered.reserve(refusedOrdinals.size());
    for(uint64_t ordinal:refusedOrdinals) {
        const RetainedLaunchFailure* matchRecord=nullptr;
        for(const auto& record:retained)
            if(record.available&&record.ordinal==ordinal) {matchRecord=&record;break;}
        if(!matchRecord)
            failVerifierRejection(session,"Retained pre-launch snapshot does not cover the refused tail",
                "a refused ordinal has no retained PRE-LAUNCH capture; refusing to mark it recovered");
        if(std::find(expected.begin(),expected.end(),ordinal)==expected.end())
            failVerifierRejection(session,"Retained pre-launch snapshot does not match the refused launch",
                "a refused ordinal is not part of this sealed receipt");
        // Recovery is bound to the rejected launch's exact image identity
        // (bindingId + certified-image digest recorded at enqueue), never to
        // whichever image happens to be uploaded or matched later.
        if(!program||matchRecord->bindingId!=program->bindingId||matchRecord->imageDigest!=imageDigest)
            failVerifierRejection(session,"Recovery image binding mismatch",
                "the refused launch's image is not the currently matched certified program; refusing to replay a different image");
        ordered.push_back(matchRecord);
    }
    for(size_t r=0;r<ordered.size();++r) {
        const auto& record=*ordered[r];
        std::uint32_t stateWords[8]{};for(unsigned w=0;w<8;++w)std::memcpy(stateWords+w,record.state.data()+(145u+w)*4u,4);
        if(r==0) {
            std::fprintf(stderr,
                "[GPU-REJECT] ordinal=%llu status=%s op=%u entryPC=0x%x top=0x%x itop=0x%x residentPC(state.w151)=0x%x\n"
                "[GPU-REJECT] image binding=%llu digest=%016llx state+dataDigest=%016llx state.w145..152=%08x %08x %08x %08x %08x %08x %08x %08x\n"
                "[GPU-REJECT] effect kindWords=%08x %08x %08x %08x q0=%08x %08x %08x %08x capacityPush=%u\n",
                static_cast<unsigned long long>(record.ordinal),
                park,record.push[4],record.push[0],record.push[2],record.push[3],stateWords[6],
                static_cast<unsigned long long>(program?program->bindingId:0u),static_cast<unsigned long long>(imageDigest),
                static_cast<unsigned long long>(captureDigest(record.state.data(),StateBytes)^captureDigest(record.data.data(),DataBytes)),
                stateWords[0],stateWords[1],stateWords[2],stateWords[3],stateWords[4],stateWords[5],stateWords[6],stateWords[7],
                record.echo[0],record.echo[1],record.echo[2],record.echo[3],
                record.echo[4],record.echo[5],record.echo[6],record.echo[7],record.push[5]);
            if(record.push[4]==0u||record.push[4]==4u)
                captureLiteralSourceCheck(record,refusedStatuses[0]);
            captureRetainedDumpIfRequested(record,refusedStatuses[0]);
        } else {
            std::fprintf(stderr,"[GPU-REJECT] tail ordinal=%llu status=0x%08x op=%u top=0x%x itop=0x%x residentPC(state.w151)=0x%x\n",
                static_cast<unsigned long long>(record.ordinal),refusedStatuses[r],record.push[4],
                record.push[2],record.push[3],stateWords[6]);
            if(record.push[4]==0u||record.push[4]==4u)
                captureLiteralSourceCheck(record,refusedStatuses[r]);
            captureRetainedDumpIfRequested(record,refusedStatuses[r]);
        }
        // Exactly-once CPU replay: restore the snapshot (VU state, data and
        // launch-time VIF controls), verify the live image digest, and run
        // the refused body through the same execute/resume path the CPU
        // fallback uses. Per ordinal; the whole refused tail replays in order.
        ReplayLaunchDiagnostic diag;
        session.waitRuntime->replayResidentLaunch(record,diag);
        const char* verdict=nullptr;
        char verdictTail[128];
        std::snprintf(verdictTail,sizeof(verdictTail),"status=0x%02x finalPC=0x%x",refusedStatuses[r]&0xffu,diag.finalPC);
        // First try kick-envelope violations — the same diagnostic covers
        // status 21 (envelope violation post-XGKICK) and status 24 (none
        // expected).
        uint32_t causeKick=8u;
        for(uint32_t k=0;k<diag.kicks && k<8u;++k) {
            const auto& kick=diag.kick[k];
            if(kick.totalBytes==0u) {
                std::snprintf(verdictTail,sizeof(verdictTail),
                    "kick%u viSrc=0x%04x addr=0x%03x bytes=0 total=0 (kernel emitOrderedXg requires total>0)",
                    k,kick.sourceVi,kick.firstAddr);
                verdict="kernel XGKICK envelope zero-total (emitOrderedXg)";
                causeKick=k;break;
            }
            if(kick.totalBytes>16384u) {
                std::snprintf(verdictTail,sizeof(verdictTail),
                    "kick%u viSrc=0x%04x addr=0x%03x bytes=%u (>16KiB envelope)",
                    k,kick.sourceVi,kick.firstAddr,kick.totalBytes);
                verdict="kernel XGKICK envelope overflow (emitOrderedXg)";
                causeKick=k;break;
            }
            if(!kick.done) {
                std::snprintf(verdictTail,sizeof(verdictTail),
                    "kick%u viSrc=0x%04x addr=0x%03x tags=%u no-EOP",
                    k,kick.sourceVi,kick.firstAddr,kick.tags);
                verdict="kernel XGKICK envelope without EOP within 256 tags";
                causeKick=k;break;
            }
        }
        if(!verdict && diag.exhausted)verdict="kernel runProgram loop exhaustion (maxPairs=65536 hit; CPU tolerates spin-out)";
        if(!verdict && diag.boundsStop)verdict="kernel default-case instructionPC refusal (out-of-envelope PC)";
        // Status separation: a status-24 refusal is literal-source (the GPU
        // wrapper compared bank words vs echo qwords); a status-21 refusal is
        // a kernel-exit reason (runProgram retired false OR vuFailed). The
        // CPU replay normally reproduces status-21 by hitting the same
        // bound; status-24 typically reproduces as a CPU-NORMAL exit (the
        // wrapper's comparison is not part of the interpreter), in which case
        // the verdict must NOT masquerade the GPU's literal-source rejection
        // as a CPU-replay abnormality.
        if(!verdict) {
            if(refusedStatuses[r]==24u) {
                verdict="kernel literal-source comparison mismatch (status 24; CPU may end normally — see the [GPU-REJECT] literal-source capture)";
            } else if(refusedStatuses[r]==21u) {
                verdict="kernel runProgram refused (status 21; CPU replay shows no specific bound — bare quantize NaN or default-case invalid PC)";
            } else if(refusedStatuses[r]>=20u && refusedStatuses[r]<=24u) {
                verdict="kernel pre-publication refusal (status in 20..24; see capture)";
            } else {
                verdict="wrapper refusal status outside 20..24";
            }
        }
        std::fprintf(stderr,
            "[GPU-REPLAY] ordinal=%llu executed=%u finalPC=0x%x ended=%u bounds=%u exhausted=%u kicks=%u verdict=%s | %s\n",
            static_cast<unsigned long long>(record.ordinal),diag.executed,diag.finalPC,
            diag.ended?1u:0u,diag.boundsStop?1u:0u,diag.exhausted?1u:0u,diag.kicks,verdict,verdictTail);
        std::fprintf(stderr,
            "[GPU-REPLAY] ordinal=%llu executed=%u finalPC=0x%x ended=%u bounds=%u exhausted=%u kicks=%u verdict=%s\n",
            static_cast<unsigned long long>(record.ordinal),diag.executed,diag.finalPC,
            diag.ended?1u:0u,diag.boundsStop?1u:0u,diag.exhausted?1u:0u,diag.kicks,verdict);
        for(uint32_t k=0;k<diag.kicks && k<4u;++k) {
            const auto& kick=diag.kick[k];
            std::fprintf(stderr,"[GPU-REPLAY] kick%u: viSrc=0x%04x addr=0x%03x bytes=%u tags=%u done=%u\n",
                k,kick.sourceVi,kick.firstAddr,kick.totalBytes,kick.tags,kick.done?1u:0u);
        }
        (void)causeKick;
        session.replayedRecoveryOrdinals.push_back(record.ordinal);
    }
    // EXPLICIT OWNERSHIP TRANSFER: the replayed interpreter state is the
    // recovered CPU truth. The GPU bank holds only pre-launch bytes, so it
    // must never export over the replay (the fallback export path rechecks
    // authority after its barrier for exactly this reason).
    session.authoritative=false;
    s_residentOwnershipTransitions.fetch_add(1,std::memory_order_relaxed);
    traceIncremental(session,"recovery-cpu-authority",(uint32_t)firstOrdinal,(uint32_t)refusedOrdinals.size(),status,true);
    // Park: the sticky verifier is terminal for GPU geometry this epoch; the
    // session continues CPU-owned under the normal record-only flush path.
    // Both the runtime admission gate and the owner itself park together —
    // a runtime-only "recoverable → continue" decision without a fenced owner
    // reinitialization leaves the owner in its parked state, so the very next
    // admit-boundary launch dereferences a failed backend and stops the
    // worker without firing the first-error latch. Until an explicit
    // reinitialization path is implemented, retain CPU ownership strictly.
    session.verifierReplayUsed=true;
    s_residentOwnerParkStatus.store(status,std::memory_order_relaxed);
    s_residentOwnerParkOrdinal.store(firstOrdinal,std::memory_order_relaxed);
    if(!s_residentOwnerParked.exchange(true,std::memory_order_acq_rel)) {
        std::fprintf(stderr,"[GPU-MIXED] recovered status=%s ordinals=%zu first=%llu — refused tail replayed on CPU exactly once, CPU is authoritative, owner parked, GPU admissions disabled until a fenced backend reinitialization or a genuine GS reset\n",
            park,refusedOrdinals.size(),static_cast<unsigned long long>(firstOrdinal));
    }
}
bool requested() {
    const char* value=std::getenv("REO_VIF1_GPU_RESIDENT");
    return value && value[0]=='1';
}
std::shared_ptr<Session> find(PS2Memory& memory) {
    std::lock_guard<std::mutex> lock(sessionsMutex);
    const auto found=sessions.find(&memory);
    return found==sessions.end()?nullptr:found->second;
}
void sealWaitReceipt(Session&,Barrier);
void requireLive(const Session& session) {
    if(session.failed)throw std::runtime_error("Resident VIF bank failed; CPU geometry fallback is forbidden");
    if(session.epoch!=currentGsEpoch())throw std::runtime_error("Resident VIF bank belongs to a retired GS epoch");
}
void append(Session& session,Operation operation) {
    requireLive(session);
    if(session.firstEntryPending)throw std::runtime_error("VIF writer overtook first-entry enrollment");
    if(!session.pending) {
        session.pending=std::make_shared<Batch>();
        session.pending->epoch=session.epoch;session.pending->bankGeneration=session.bankGeneration;
        if(!session.coldSent)session.pending->cold=session.cold;
    }
    // Batch overflow is a SUSPECTED CAUSE of the resident-mode terminal tag
    // regression (see the rotate comment below). A single record larger than
    // the whole batch bound can never satisfy any rotation, so it is rejected
    // unconditionally, before and after every rotation, in BOTH modes.
    if(operation.payload.size()>MaxBatchBytes)
        throw std::runtime_error("Resident VIF batch full; single record exceeds the batch byte bound");
    if(session.pending->operations.size()==MaxOperations ||
       operation.payload.size()>MaxBatchBytes-session.pending->payloadBytes) {
        // Rotation is restricted to explicit record-only incremental mode
        // (allowIncrementalFallback with an incomplete registry AND no live
        // GPU bank ownership). In that mode the recorded prefix has no GPU
        // consumer bound to the batch boundary, so rotate the immutable
        // history instead of throwing: throwing unwinds processVIF1Data
        // mid-chain with the parse position unadvanced and skips the DMA
        // completion publication, which starves the guest ring of its
        // terminal tag IRQ and stalls loading with a zero/REFE terminal tag.
        // CPU banks were consumed in lock step by the dual-written fallback
        // path, so discarding the historical prefix is semantically inert,
        // and any later import re-carries the whole current CPU bank anyway.
        // Any other mode (full-GPU complete registry, cold component
        // enrollment, or a per-program-admission session whose bank is
        // currently GPU-owned) keeps the strict bounded-prefix throw: there
        // a real ordered prefix is required at submission because recorded
        // uploads are required GPU work.
        const bool incrementalRecordOnly=session.registry->allowIncrementalFallback && !session.registry->complete() && !session.authoritative;
        if(incrementalRecordOnly) {
            traceIncremental(session,"rotate-ops",session.pending->operations.size(),session.pending->payloadBytes,operation.payload.size(),true);
            validate(*session.pending);
            session.pending=std::make_shared<Batch>();
            session.pending->epoch=session.epoch;
            session.pending->bankGeneration=session.bankGeneration;
        } else {
            throw std::runtime_error("Resident VIF batch full; drain the real command prefix before continuing");
        }
    }
    session.pending->payloadBytes+=uint32_t(operation.payload.size());
    session.pending->operations.push_back(std::move(operation));
    // Authoritative means the GPU backend owns the VU data bank, so guest VU
    // reads must observe it rather than the CPU cold bank. In full-GPU mode
    // (complete registry) every launch runs on the GPU, so the bank is owned
    // from the first upload. With explicit incremental enrollment (incomplete
    // registry) every launch falls back to CPU from coherent dual-written
    // banks, so the CPU bank stays authoritative and reads keep observing it.
    session.unsealedBankWork=true;
    if(session.registry->complete())session.authoritative=true;
}
void flushPending(Session& session) {
    if(!session.pending || session.pending->operations.empty())return;
    traceIncremental(session,"flush",session.pending->operations.size(),session.pending->payloadBytes,0u,false);
    validate(*session.pending);
    std::shared_ptr<const Batch> immutable=std::move(session.pending);
    // Incremental record-only rollout (incomplete registry, no GPU bank
    // ownership) never launches on the GPU, so a record-only batch has no GPU
    // work to submit. Skipping the owner avoids the cold() GPU-object
    // allocation on the GS worker (ProgramBank/Strip/Unpack), which would
    // stall the guest's GIF flow during loading. Full-GPU mode and a
    // per-program-admission session with a live imported bank still submit
    // through PATH1 at the semantic launch frontier.
    if(session.registry->complete() ||
       (session.registry->perProgramAdmission && session.authoritative)) {
        submitResidentPath1(*session.arbiter,[immutable]{
            if(fixtureRequested() && waitFixture.queue)waitFixture.queue(immutable);
            else queueBackendBatch(immutable);
        });
    }
    session.coldSent=true;
}
std::shared_ptr<const Program> match(Session& session) {
    if(session.matchedCodeGeneration==session.codeGeneration)return session.matchedProgram;
    const auto* image=session.memory->getVU1Code();
    if(!image)throw std::runtime_error("Missing VU micro-memory identity");
    session.matchedCodeGeneration=session.codeGeneration;session.matchedProgram.reset();
    for(const auto& program:session.registry->programs)
        if(std::memcmp(program->exactImage.data(),image,CodeBytes)==0){session.matchedProgram=program;break;}
    return session.matchedProgram;
}
}
void registerBeforeBoot(std::shared_ptr<const Registry> value) {
    std::lock_guard<std::mutex> lock(sessionsMutex);
    if(!sessions.empty())throw std::logic_error("Resident VIF registry changed during a running session");
    registration=std::move(value);
}
void bindCold(PS2Memory& memory,GifArbiter& arbiter,const VU1State& state) {
    static_assert(sizeof(VU1State)==StateBytes,"Resident raw state ABI changed");
    if(!requested())return;
    std::lock_guard<std::mutex> lock(sessionsMutex);
    if(!registration || (!registration->complete()&&!registration->authenticColdComponentEnrollment&&!registration->allowIncrementalFallback))
        throw std::runtime_error("REO_VIF1_GPU_RESIDENT requested before full program/effect/coherence registry is certified");
    if(registration->authenticColdComponentEnrollment&&
       (registration->complete()||!registration->programs.empty()||registration->literalEffect))
        throw std::runtime_error("Cold component VIF registration cannot claim a numerical launch registry");
    if(sessions.count(&memory))throw std::logic_error("Resident VIF bank already bound; retire before rebind");
    if(!memory.getVU1Data())throw std::runtime_error("No cold VU data bank");

    auto cold=std::make_shared<ColdBank>();
    std::memcpy(cold->state.data(),&state,StateBytes);
    std::memcpy(cold->data.data(),memory.getVU1Data(),DataBytes);
    std::memcpy(cold->row.data(),memory.vif1_regs.row,16);
    std::memcpy(cold->column.data(),memory.vif1_regs.col,16);
    cold->cycle=memory.vif1_regs.cycle;cold->mode=memory.vif1_regs.mode;cold->mask=memory.vif1_regs.mask;
    auto session=std::make_shared<Session>();session->memory=&memory;session->arbiter=&arbiter;
    session->registry=registration;session->cold=cold;session->epoch=currentGsEpoch();
    if(const auto found=waitRuntimes.find(&memory);found!=waitRuntimes.end())session->waitRuntime=found->second;
    if(waitRequested() && !session->waitRuntime)throw std::runtime_error("Resident wait mode requires its actual guest CPU owner before binding");
    session->literalCommands=std::make_unique<LiteralCommands>(cold->cycle,cold->mode);
    if(!session->epoch)throw std::runtime_error("Resident VIF requires a live GS owner epoch");
    armArbiter(arbiter);sessions.emplace(&memory,std::move(session));
}
bool enabled(PS2Memory& memory){return bool(find(memory));}
bool resident(PS2Memory& memory) {
    const auto session=find(memory);if(!session)return false;
    std::lock_guard<std::recursive_mutex> lock(session->mutex);return session->authoritative;
}
void codeUploaded(PS2Memory& memory) {
    const auto session=find(memory);if(!session)return;
    std::lock_guard<std::recursive_mutex> lock(session->mutex);requireLive(*session);++session->codeGeneration;
    // Old immutable launch bindings keep their codeGeneration and exact image.
    // MPG copies microcode only; it never touches the resident data bank.
}
bool control(PS2Memory& memory,uint32_t offset,const void* bits,uint32_t bytes) {
    const auto session=find(memory);if(!session)return false;
    if(!bits)throw std::invalid_argument("Null resident VIF control payload");
    const bool vector=(offset==0 || offset==16) && bytes==16;
    const bool scalar=offset<=40 && !(offset&3u) && bytes==4;
    if(!vector&&!scalar)throw std::invalid_argument("Unsupported resident VIF control register");
    std::lock_guard<std::recursive_mutex> lock(session->mutex);
    Operation operation{};operation.kind=Kind::Control;operation.controlByte=offset;
    const auto* raw=static_cast<const uint8_t*>(bits);operation.payload.assign(raw,raw+bytes);
    append(*session,std::move(operation));session->literalCommands->control(offset,bits,bytes);return true;
}
bool unpack(PS2Memory& memory,uint32_t command,uint32_t tops,const uint8_t* raw,uint32_t bytes) {
    const auto session=find(memory);if(!session)return false;
    if(!raw || !bytes || bytes>4096 || (bytes&3u))throw std::invalid_argument("Incomplete raw resident UNPACK");
    std::lock_guard<std::recursive_mutex> lock(session->mutex);
    traceIncremental(*session,"unpack",command,bytes,tops);
    Operation operation{};operation.kind=Kind::Unpack;operation.command=command;
    operation.latchedTops=tops;operation.payload.assign(raw,raw+bytes);
    append(*session,std::move(operation));session->literalCommands->upload(command,tops,raw,bytes);return true;
}
void opaqueParentUnpack(PS2Memory& memory,Operation operation) {
    const auto session=find(memory);
    // This token already names an owned GPU source; absent destination
    // ownership cannot fall through to raw CPU payload interpretation.
    if(!session)throw std::runtime_error("Opaque parent upload has no actual resident VIF owner");
    std::lock_guard<std::recursive_mutex> lock(session->mutex);requireLive(*session);
    Batch envelope{};envelope.epoch=session->epoch;envelope.bankGeneration=session->bankGeneration;
    envelope.operations.push_back(operation);validate(envelope);
    if(operation.kind!=Kind::OpaqueLeaseUnpack)
        throw std::invalid_argument("Not an actual opaque parent upload operation");
    const auto& stamp=operation.opaqueLease->stamp();
    if(stamp.command!=0x6cf80000u||stamp.bytes!=3968u)
        throw std::invalid_argument("Not the exact parent payload command");
    try {
        // No memcpy of F80 and no LiteralCommands.upload(raw). Invalidation
        // keeps other actual RAW control/tag facts and forbids stale HostEcho.
        session->literalCommands->opaqueParentUpload(operation.command,operation.latchedTops,3968u);
        append(*session,std::move(operation));
    } catch(...) {session->failed=true;throw;}
}
bool launch(PS2Memory& memory,VU1State& state,bool resume,uint32_t startPC,uint32_t itop) {
    const auto session=find(memory);if(!session)return false;
    std::lock_guard<std::recursive_mutex> lock(session->mutex);requireLive(*session);
    if(session->registry->authenticColdComponentEnrollment)
        throw std::runtime_error("Cold component enrollment cannot admit a numerical VU launch");
    // MSCNT also uses the currently uploaded exact image. An MPG switch must
    // never silently execute the old program at the resident continuation PC.
    const auto program=match(*session);
    // An incomplete registry falls back to CPU for an unknown image, an
    // unsupported/uncertified entry point or an uncertified effect. Per-program
    // admission (packager opt-in) is the ONLY incremental GPU path: exactly the
    // images whose admittedFreshPCs carries genuine retained-cold device parity
    // evidence, fresh entries only. Everything else falls back — and when the
    // GPU bank previously owned the state, the fallback FIRST retires every
    // enrolled GPU work, exports the GPU-computed architectural state and
    // restores it (register/flag/continuation carry, not just the data bank)
    // into the guest interpreter before CPU execution.
    // Verifier-rejection recovery: once a refused tail has been replayed on
    // CPU, no further GPU admissions (the unadmitted branch below restores
    // CPU ownership via the normal export handoff on the first post-recovery
    // launch; the re-arming requires a genuine GS reset).
    // The LIVE CPU continuation PC, captured before any import/export
    // decision: for a first crossing this is exactly the state the GPU bank
    // would inherit; for a refused continuation it is the evidence of what
    // the interpreter was about to resume (answers: authentic, imported
    // wrong, or simply outside the certified continuation envelope).
    const uint32_t liveContinuationPC=state.pc;
    // Resolve literal command metadata before transferring ownership. An
    // unknown envelope must use the normal GPU->CPU handoff, never return to
    // the interpreter with a stale CPU bank after importing GPU authority.
    Operation operation{};operation.kind=Kind::Launch;operation.program=program;
    operation.startPC=startPC;operation.resume=resume;operation.codeGeneration=session->codeGeneration;
    operation.top=memory.vif1_regs.top&1023u;operation.itop=itop&1023u;operation.ordinal=session->nextOrdinal;
    bool known=false;
    if(program && program->accepts(startPC,resume)) {
        const LiteralPolicy policy{program->entryZeroHasNoEvent,program->variableOutputCount,program->inputTagOffsetFromTop};
        known=session->registry->literalEffect?
            session->registry->literalEffect(*program,*session->literalCommands,resume,startPC,operation.top,operation.effect):
            describeLiteralLaunch(*session->literalCommands,policy,resume,startPC,operation.top,operation.effect);
    }
    const bool parked=s_residentOwnerParked.load(std::memory_order_acquire);
    // Admission restriction: a resume (MSCNT continuation) may only be
    // GPU-admitted when the session ALREADY owns the GPU bank, OR the
    // continuation lives outside the binary's UNCOVERED CPU-continuation
    // set. The catalogue evidence (reo-gpu-geometry14/build evidence.json)
    // identifies only PCs 0x0 and 0x58 as UNCOVERED — i.e. NOT included in
    // any device-proven case for this binary. All other PC values the room
    // issues as continuations ARE in evidence (527-static proven at static-PC0128
    // and static-PC0528 from a full device-actual-GPU MSCAL, plus real op4
    // MSCNT continuation on the SAME GPU bank for those PCs, plus
    // ITOP-changed variants). The empirical oracle for the cpu→gpu crossing
    // of a non-UNCOVERED PC is the GPU kernel's own verifier: if it accepts
    // the captured dispatch we admit and run; if it refuses we fall back to
    // CPU via the existing recovery flow. The live CPU continuation PC is
    // captured BEFORE the import decision so the log answers whether PC was
    // authentic, imported wrong, or simply outside the certified envelope.
    const bool admissibleContinuationPc =
        liveContinuationPC!=0u && liveContinuationPC!=0x58u;
    if(!parked && !session->registry->complete() && session->registry->perProgramAdmission &&
       known && program && program->accepts(startPC,resume) && program->admitsGpu(startPC,resume) &&
       (!resume || session->authoritative || admissibleContinuationPc)) {
        if(!session->authoritative) {
            // CPU->GPU ownership transition. The bindCold() snapshot is stale
            // after any CPU program ran; import the CURRENT architectural
            // state/data/controls. Every recorded upload was dual-written to
            // the CPU bank and the import copies that bank byte-for-byte, so
            // the recorded prefix contains no required GPU work at this point
            // and is discarded rather than replayed.
            if(session->pending)
                session->pending.reset();
            Handoff handoff{};
            handoff.epoch=session->epoch;handoff.bankGeneration=session->bankGeneration;
            std::memcpy(handoff.state.data(),&state,StateBytes);
            const auto* bank=memory.getVU1Data();
            if(!bank)throw std::runtime_error("CPU->GPU handoff has no current CPU VU data bank");
            std::memcpy(handoff.data.data(),bank,DataBytes);
            std::memcpy(handoff.row.data(),memory.vif1_regs.row,16);
            std::memcpy(handoff.column.data(),memory.vif1_regs.col,16);
            handoff.cycle=memory.vif1_regs.cycle;handoff.mode=memory.vif1_regs.mode;handoff.mask=memory.vif1_regs.mask;
            importBackendHandoff(handoff);
            // Cold snapshot consumed: the GPU bank originates from the current
            // import, so no later batch may reinitialize it from the boot bank.
            session->coldSent=true;session->authoritative=true;
            s_residentOwnershipTransitions.fetch_add(1,std::memory_order_relaxed);
            traceIncremental(*session,"import-crossing",liveContinuationPC,resume?1u:0u,(uint32_t)session->nextOrdinal,true);
        }
    } else if(!session->registry->complete()) {
        if(resume && !session->authoritative) {
            // Bounded evidence: a continuation outside a GPU-owned certified
            // chain stays on CPU (see the admission restriction above). The
            // live PC is what the interpreter would have resumed from.
            static std::atomic<uint32_t> continuationRefusals{0};
            const uint32_t printed=continuationRefusals.fetch_add(1,std::memory_order_relaxed);
            if(printed<8u)
                std::fprintf(stderr,"[GPU-MIXED] cpu-continuation resume livePC=0x%x itop=%u ordinal=%llu total=%llu — continuation outside a GPU-owned certified chain stays on CPU\n",
                    liveContinuationPC,itop&1023u,static_cast<unsigned long long>(session->nextOrdinal),
                    static_cast<unsigned long long>(printed+1u));
        }
        if(session->authoritative) {
            if(session->unsealedBankWork)barrier(memory,Barrier::GuestRead);
            // Recheck authority after the barrier: recovery of a verifier
            // rejection inside that barrier transfers ownership to the CPU
            // explicitly, and the replayed CPU state must never be
            // overwritten by a GPU export of the pre-launch bank.
            if(!session->authoritative) {
                traceIncremental(*session,"recovery-held-export",(uint32_t)session->nextOrdinal,0u,1u,true);
                return false;
            }
            Handoff handoff{};
            handoff.epoch=session->epoch;handoff.bankGeneration=session->bankGeneration;
            exportBackendHandoff(handoff);
            std::memcpy(&state,handoff.state.data(),StateBytes);
            auto* bank=memory.getVU1Data();
            if(!bank)throw std::runtime_error("GPU->CPU handoff has no CPU VU data bank");
            std::memcpy(bank,handoff.data.data(),DataBytes);
            std::memcpy(memory.vif1_regs.row,handoff.row.data(),16);
            std::memcpy(memory.vif1_regs.col,handoff.column.data(),16);
            memory.vif1_regs.cycle=handoff.cycle;memory.vif1_regs.mode=handoff.mode;memory.vif1_regs.mask=handoff.mask;
            session->authoritative=false;
            s_residentOwnershipTransitions.fetch_add(1,std::memory_order_relaxed);
            s_residentFallbackWithRestore.fetch_add(1,std::memory_order_relaxed);
            traceIncremental(*session,"export-restore",(uint32_t)session->nextOrdinal,(uint32_t)s_residentFallbackWithRestore.load(std::memory_order_relaxed)%32u,1u,true);
        }
        return false;
    }
    // MSCNT also uses the currently uploaded exact image. An MPG switch must
    // never silently execute the old program at the resident continuation PC.
    if(!program || !program->accepts(startPC,resume)) {
        if(session->authoritative)
            throw std::runtime_error("Resident authoritative launch has an uncertified image or entry");
        return false;
    }
    if(session->submittedOrdinals.size()==MaxLaunches)
        throw std::runtime_error("Resident VU launches require a real owner barrier before slot reuse");
    if(!known) {
        // A full-coverage owner cannot silently fall through to a stale CPU
        // bank. Incremental unknown envelopes already took the handoff above.
        if(session->authoritative)
            throw std::runtime_error("Resident authoritative launch has an uncertified literal envelope");
        return false;
    }
    operation.orderedStream=describeOrderedStream(*session->literalCommands,operation.top,operation.effect,resume);
    const auto literal=operation.effect;const uint32_t literalTop=operation.top;
    append(*session,std::move(operation));flushPending(*session);
    session->literalCommands->afterGpuLaunch(*program,literalTop,literal);
    const uint64_t admittedOrdinal=session->nextOrdinal++;
    session->submittedOrdinals.push_back(admittedOrdinal);session->resumeProgram=program;
    // Every admitted launch prints exactly once (independent of the sampled
    // trace stream) so the mixed-execution run is countable from the log.
    // livePC = the CPU continuation PC captured before any import decision.
    std::fprintf(stderr,"[GPU-MIXED] gpu-launch pc=%u resume=%u livePC=0x%x ordinal=%llu\n",
        startPC,resume?1u:0u,liveContinuationPC,static_cast<unsigned long long>(admittedOrdinal));
    s_residentGpuLaunches.fetch_add(1,std::memory_order_relaxed);
    return true;
}
uint64_t residentGpuLaunchCount()noexcept{return s_residentGpuLaunches.load(std::memory_order_relaxed);}
uint64_t residentCpuFallbackWithRestoreCount()noexcept{return s_residentFallbackWithRestore.load(std::memory_order_relaxed);}
uint64_t residentOwnershipTransitionCount()noexcept{return s_residentOwnershipTransitions.load(std::memory_order_relaxed);}
void drainTail(PS2Memory& memory) {
    const auto session=find(memory);if(!session)return;
    std::lock_guard<std::recursive_mutex> lock(session->mutex);flushPending(*session);
    // One-line mixed-execution accounting for the run receipt. Exact numbers
    // from the same monotonic counters the accessors expose.
    if(session->registry->perProgramAdmission)
        std::fprintf(stderr,"[GPU-MIXED] summary gpuLaunches=%llu cpuFallbackWithRestore=%llu ownershipTransitions=%llu\n",
            static_cast<unsigned long long>(residentGpuLaunchCount()),
            static_cast<unsigned long long>(residentCpuFallbackWithRestoreCount()),
            static_cast<unsigned long long>(s_residentOwnershipTransitions.load(std::memory_order_relaxed)));
    if(s_residentOwnerParked.load(std::memory_order_relaxed)) {
        char park[16]{};std::snprintf(park,sizeof(park),"0x%08x",s_residentOwnerParkStatus.load(std::memory_order_relaxed));
        std::fprintf(stderr,"[GPU-MIXED] park parked=%u status=%s parkOrdinal=%llu (the whole-owner verifier refused a prefix job; the refused tail was replayed on CPU exactly once — see [GPU-REPLAY])\n",
            s_residentOwnerParked.load(std::memory_order_relaxed)?1u:0u,park,
            static_cast<unsigned long long>(s_residentOwnerParkOrdinal.load(std::memory_order_relaxed)));
    }
}
void barrier(PS2Memory& memory,Barrier reason) {
    const auto session=find(memory);if(!session)return;
    if(waitRequested()) {
        for(;;) {
            {std::lock_guard<std::recursive_mutex> guard(session->mutex);sealWaitReceipt(*session,reason);}
            if(ps2IoRegLockDepth()!=0)return; // Ordered parser FLUSH; no caller wait inside IO.
            settleResidentWaits(memory);
            std::lock_guard<std::recursive_mutex> guard(session->mutex);requireLive(*session);
            if(!session->unsealedBankWork)break;
        }
        return;
    }
    std::lock_guard<std::recursive_mutex> lock(session->mutex);requireLive(*session);
    traceIncremental(*session,"barrier",(uint32_t)reason,session->unsealedBankWork?1u:0u,session->authoritative?1u:0u);
    if(!session->authoritative) {
        // Record-only CPU session (incremental, no GPU work): flush the recorded
        // operations and resolve the unsealed-work flag WITHOUT requiring a GPU
        // retirement receipt. The CPU bank stays authoritative. Real GPU waits
        // (the authoritative path below) are untouched.
        flushPending(*session);
        session->unsealedBankWork=false;
        return;
    }
    flushPending(*session);session->arbiter->drain();
    auto completions=retireBackend(reason,session->epoch,session->bankGeneration);
    if(completions.size()!=session->submittedOrdinals.size()) {
        session->failed=true;
        throw std::runtime_error("GPU retirement did not cover every queued VU launch");
    }
    bool replayedTail=false;
    std::vector<uint64_t> refusedOrdinals;std::vector<uint32_t> refusedStatuses;
    for(size_t i=0;i<completions.size();++i) {
        const auto& result=completions[i];
        if(result.epoch!=session->epoch || result.bankGeneration!=session->bankGeneration ||
           result.ordinal!=session->submittedOrdinals[i]) {
            session->failed=true;
            throw std::runtime_error("Stale or unordered actual VU device completion");
        }
        if(result.status) {
            // Strict verifier contract with EXACTLY-ONCE CPU recovery: failed
            // completions are a successful final receipt only after the whole
            // refused tail is replayed on CPU from its retained pre-launch
            // snapshots — one replay per refused ordinal, in ordinal order.
            if(!(!session->registry->complete() && session->registry->perProgramAdmission)) {
                session->failed=true;
                throw std::runtime_error("Failed, stale or unordered actual VU device completion");
            }
            replayedTail=true;
            refusedOrdinals.push_back(result.ordinal);refusedStatuses.push_back(result.status);
            continue;
        }
        if(result.ordinal!=session->retiredOrdinal+1 || result.exhausted || !result.ended) {
            session->failed=true;
            throw std::runtime_error("Failed, stale or unordered actual VU device completion");
        }
        session->retiredOrdinal=result.ordinal;
    }
    if(replayedTail) {
        // Every refused ordinal's body has been replayed on CPU here (the
        // recovery throws when any refused ordinal cannot be retained), so
        // the receipt covers the whole submitted tail.
        replayVerifierRejection(*session,session->submittedOrdinals,refusedOrdinals,refusedStatuses);
        session->retiredOrdinal=session->submittedOrdinals.back();
    }
    session->submittedOrdinals.clear();session->unsealedBankWork=false;
    // Existing VIF DMA completion bits/IRQ writes occur AFTER this returns.
    // Enqueue/worker callback completion alone never authorizes completion.
}
bool readMapped(PS2Memory& memory,uint32_t address,void* destination,uint32_t bytes) {
    const uint32_t physical=address&0x1fffffffu;
    if(physical>=0x10003D00u && physical<0x10003D80u && find(memory)) {
        if(!destination || !bytes || bytes>16 || (address&(bytes-1u)))throw std::out_of_range("Resident ROW/COL bus read alignment/bounds");
        uint32_t value=0;readControlMmio(memory,physical&~15u,value);
        std::memset(destination,0,bytes);const uint32_t inside=physical&15u;
        if(inside<4u)std::memcpy(destination,reinterpret_cast<const uint8_t*>(&value)+inside,std::min(bytes,4u-inside));
        return true;
    }
    if(physical<PS2_VU1_DATA_BASE || physical>=PS2_VU1_DATA_BASE+DataBytes)return false;
    const auto session=find(memory);if(!session)return false;
    const uint32_t offset=physical-PS2_VU1_DATA_BASE;
    if(!destination || !bytes || bytes>DataBytes-offset)throw std::out_of_range("Mapped resident VU read bounds");
    if((bytes==2 || bytes==4 || bytes==8 || bytes==16) && (address&(bytes-1u)))throw std::runtime_error("Unaligned mapped resident VU read");
    if(!resident(memory)) {
        // Startup reads before any accepted resident control/upload/launch
        // still observe the authoritative CPU cold bank, without a GPU job.
        std::memcpy(destination,memory.getVU1Data()+offset,bytes);return true;
    }
    barrier(memory,Barrier::GuestRead);
    if(fixtureRequested() && waitFixture.readData)waitFixture.readData(offset,static_cast<uint8_t*>(destination),bytes);
    else readBackendData(offset,static_cast<uint8_t*>(destination),bytes);
    return true;
}
bool writeMapped(PS2Memory& memory,uint32_t address,const void* source,uint32_t bytes) {
    const uint32_t physical=address&0x1fffffffu;
    if(physical>=0x10003D00u && physical<0x10003D80u) {
        const auto session=find(memory);if(!session)return false;
        if(!source || !bytes || bytes>16 || (address&(bytes-1u)))throw std::out_of_range("Resident ROW/COL bus write alignment/bounds");
        const uint32_t inside=physical&15u;if(inside>=4u)return true;
        const uint32_t count=std::min(bytes,4u-inside),offset=((physical-0x10003D00u)/16u)*4u+inside;
        const auto* raw=static_cast<const uint8_t*>(source);std::lock_guard<std::recursive_mutex> lock(session->mutex);
        Operation operation{};operation.kind=Kind::ControlByteWrite;operation.controlByte=offset;
        operation.payload.assign(raw,raw+count);append(*session,std::move(operation));
        // Dual-write: keep the CPU VIF ROW/COL mirror coherent for CPU fallback
        // launches, mirroring writeControlMmio. Offset 0..15 is ROW, 16..31 COL.
        if(offset<16u)std::memcpy(reinterpret_cast<uint8_t*>(memory.vif1_regs.row)+offset,raw,count);
        else std::memcpy(reinterpret_cast<uint8_t*>(memory.vif1_regs.col)+offset-16u,raw,count);
        return true;
    }
    if(physical<PS2_VU1_DATA_BASE || physical>=PS2_VU1_DATA_BASE+DataBytes)return false;
    const auto session=find(memory);if(!session)return false;
    const uint32_t offset=physical-PS2_VU1_DATA_BASE;
    if(!source || !bytes || bytes>4096 || bytes>DataBytes-offset)throw std::out_of_range("Mapped resident VU write bounds");
    if((bytes==2 || bytes==4 || bytes==8 || bytes==16) && (address&(bytes-1u)))throw std::runtime_error("Unaligned mapped resident VU write");
    std::lock_guard<std::recursive_mutex> lock(session->mutex);
    Operation operation{};operation.kind=Kind::DataWrite;operation.controlByte=offset;
    const auto* raw=static_cast<const uint8_t*>(source);operation.payload.assign(raw,raw+bytes);
    append(*session,std::move(operation));session->literalCommands->byteWrite(offset,raw,bytes);
    // Dual-write: keep the CPU VU data bank coherent for CPU fallback launches.
    if(auto* bank=memory.getVU1Data())std::memcpy(bank+offset,raw,bytes);
    return true;
}
bool readControlMmio(PS2Memory& memory,uint32_t address,uint32_t& value) {
    if(address<0x10003D00u || address>=0x10003D80u || (address&15u))return false;
    const auto session=find(memory);if(!session)return false;
    const uint32_t index=(address-0x10003D00u)/16u;
    if(!resident(memory)){value=index<4?memory.vif1_regs.row[index]:memory.vif1_regs.col[index-4];return true;}
    barrier(memory,Barrier::GuestRead);
    if(fixtureRequested() && waitFixture.readControls)waitFixture.readControls(index*4u,reinterpret_cast<uint8_t*>(&value),4);
    else readBackendControls(index*4u,reinterpret_cast<uint8_t*>(&value),4);
    return true;
}
bool writeControlMmio(PS2Memory& memory,uint32_t address,uint32_t value) {
    if(address<0x10003D00u || address>=0x10003D80u || (address&15u))return false;
    if(!find(memory))return false;
    const uint32_t index=(address-0x10003D00u)/16u;
    // CPU mirrors track only raw command writes; mode2-updated ROW remains GPU
    // authoritative and is read through the explicit readControlMmio barrier.
    if(index<4)memory.vif1_regs.row[index]=value;else memory.vif1_regs.col[index-4]=value;
    const auto session=find(memory);std::lock_guard<std::recursive_mutex> lock(session->mutex);
    Operation operation{};operation.kind=Kind::Control;operation.controlByte=index*4u;
    operation.payload.resize(4);std::memcpy(operation.payload.data(),&value,4);
    append(*session,std::move(operation));return true;
}
void resetVifControls(PS2Memory& memory) {
    const auto session=find(memory);if(!session)return;
    // FBRST zero writes (ROW, COL, cycle, mode, mask) are appended to the pending
    // batch BEFORE barrier(VifFlush), so one submission and one retirement cover
    // the prior work and the reset instead of retiring first and then shipping a
    // control-only batch that the next barrier must retire again.
    //
    // Ordering: every admitted launch is flushed into its own submitted batch at
    // launch time, so the pending batch holds only later uploads/controls; the
    // zeroes execute after every earlier launch in GPU stream order, and earlier
    // launches keep their own controls. LiteralCommands only describes FUTURE
    // launches; the verifier replay restores each launch's retained snapshot.
    //
    // CPU mirror: ps2_memory.cpp (VIF1_FBRST bit0) calls this BEFORE it memsets
    // vif1_regs. That order is required: the barrier may replay refused launches
    // on CPU, which restores their launch-time controls into vif1_regs; the
    // memset afterwards leaves the mirror zeroed for CPU fallback and reads.
    //
    // Capacity: the old order drained first and appended to an empty batch. A
    // nearly full pending batch must be submitted (ordered, no wait) rather than
    // overflow, which throws on GPU-owned sessions and rotates away history in
    // record-only mode.
    constexpr uint32_t ResetOperations=5,ResetBytes=16+16+4+4+4;
    {
        std::lock_guard<std::recursive_mutex> lock(session->mutex);requireLive(*session);
        if(session->pending && (session->pending->operations.size()+ResetOperations>MaxOperations ||
                                session->pending->payloadBytes+ResetBytes>MaxBatchBytes))
            flushPending(*session);
    }
    const uint32_t zero[4]{};
    control(memory,0,zero,16);control(memory,16,zero,16);
    control(memory,32,zero,4);control(memory,36,zero,4);control(memory,40,zero,4);
    barrier(memory,Barrier::VifFlush);
}
void beforeColdReset(PS2Memory& memory) {
    const auto session=find(memory);if(!session)return;
    barrier(memory,Barrier::Reset);
    disarmArbiter(*session->arbiter);
    std::lock_guard<std::mutex> lock(sessionsMutex);sessions.erase(&memory);waitRuntimes.erase(&memory);
}
void releaseAfterGsStop(PS2Memory& memory) {
    // Call ONLY after the existing GS worker join and device retirement. No
    // pending callback references PS2Memory; batches own their raw byte copies.
    std::lock_guard<std::mutex> lock(sessionsMutex);
    const auto found=sessions.find(&memory);if(found!=sessions.end())disarmArbiter(*found->second->arbiter);
    if(found!=sessions.end()) {std::lock_guard<std::recursive_mutex> guard(found->second->mutex);found->second->failed=true;}
    sessions.erase(&memory);waitRuntimes.erase(&memory);
}
void beforeGsReset() {
    std::vector<std::shared_ptr<Session>> active;
    {std::lock_guard<std::mutex> lock(sessionsMutex);for(const auto& entry:sessions)active.push_back(entry.second);}
    // Called on the CPU producer BEFORE front epoch mutation and without any
    // GS front/FIFO lock. Worker waits never require a callback into the guest.
    for(const auto& session:active)barrier(*session->memory,Barrier::Reset);
}
void afterGsReset(uint64_t newEpoch) {
    std::vector<std::shared_ptr<Session>> active;
    {std::lock_guard<std::mutex> lock(sessionsMutex);for(const auto& entry:sessions)active.push_back(entry.second);}
    for(const auto& session:active) {
        std::lock_guard<std::recursive_mutex> lock(session->mutex);
        if(session->failed || !session->submittedOrdinals.empty() || !session->waitReceipts.empty() ||
           !session->waitPublications.empty() || session->pending || newEpoch<=session->epoch)
            throw std::runtime_error("GS epoch advance requires retired resident commands");
        // Keep authority, bankGeneration, exact VU state/data, resume identity,
        // GPU-mutated ROW, codeGeneration and ordinal history. No cold upload.
        session->epoch=newEpoch;
        // VU banks survive GS reset; epoch-scoped CPU source certificates do not.
        session->literalCommands->afterGpuLaunch();
    }
}
namespace {
// Process environment switches, fixed before start; read once because finishResidentMemoryWrite
// asks on every memory-mapped register write and getenv scans the environment under a lock.
bool waitRequested() {
    static const bool requested=[]{const char* value=std::getenv("REO_VIF1_GPU_WAIT_RELEASE");
        return value && std::strcmp(value,"1")==0;}();
    return requested;
}
bool asyncRequested() {
    static const bool requested=[]{const char* value=std::getenv("REO_VIF1_GPU_ASYNC_DMA");
        return value && std::strcmp(value,"1")==0;}();
    return waitRequested() && requested;
}
bool fixtureRequested() {
    static const bool requested=[]{const char* value=std::getenv("REO_RESIDENT_WAIT_TEST");
        return value && std::strcmp(value,"1")==0;}();
    return requested;
}
thread_local std::unordered_set<PS2Memory*> localWaitHandoffs;
thread_local bool fixtureRawPeek=false;
void waitOutsideGuest(const std::shared_ptr<Session>& session,const std::shared_ptr<WaitReceipt>& receipt,
                      std::vector<Retired>& result) {
    if(ps2IoRegLockDepth()!=0)throw std::logic_error("Resident fence wait is still under recursive IO ownership");
    if(!session->waitRuntime)throw std::logic_error("Resident fence wait has no bound guest CPU owner");
    // This scope uses the real existing scheduler and restores every recursive
    // guest level on result/error/stop. No session/arbiter/FIFO mutex is held.
    PS2Runtime::GuestExecutionReleaseScope release(session->waitRuntime);
    result=receipt->request->wait();
}
void validateWaitReceipt(Session& session,const WaitReceipt& receipt,const std::vector<Retired>& result) {
    if(receipt.epoch!=session.epoch || receipt.generation!=session.bankGeneration ||
       receipt.expected.size()!=result.size())
        throw std::runtime_error("Resident receipt no longer covers the sealed bank/prefix");
    bool replayedTail=false;
    std::vector<uint64_t> refusedOrdinals;std::vector<uint32_t> refusedStatuses;
    for(size_t i=0;i<result.size();++i) {
        const auto &actual=result[i];
        if(actual.epoch!=receipt.epoch || actual.bankGeneration!=receipt.generation ||
           actual.ordinal!=receipt.expected[i])
            throw std::runtime_error("Resident receipt no longer covers the sealed bank/prefix");
        if(actual.status) {
            // STRICT verifier contract with an exactly-once CPU recovery: a
            // nonzero completion status is a successful final receipt only
            // after the WHOLE refused tail is replayed on CPU from its
            // retained pre-launch snapshots — one replay per refused ordinal,
            // in ordinal order (replayVerifierRejection throws when any
            // refusal is not replayable — statuses outside the certified
            // wrapper's pre-publication set, no retained snapshot for an
            // ordinal, image-binding mismatch, or a repeated ordinal). The
            // recovery/replay is a per-program-admission session fallback
            // only; complete registries and fixtures keep the strict fatal
            // contract.
            if(!(!session.registry->complete() && session.registry->perProgramAdmission))
                throw std::runtime_error("Failed, stale or unordered actual resident wait completion");
            replayedTail=true;
            refusedOrdinals.push_back(actual.ordinal);refusedStatuses.push_back(actual.status);
            continue;
        }
        if(actual.ordinal!=session.retiredOrdinal+1 || actual.exhausted || !actual.ended)
            throw std::runtime_error("Failed, stale or unordered actual resident wait completion");
        session.retiredOrdinal=actual.ordinal;
    }
    if(replayedTail) {
        // Every refused ordinal's body has been replayed on CPU here (the
        // recovery throws when any refused ordinal cannot be retained), so
        // the receipt covers the whole sealed tail.
        replayVerifierRejection(session,receipt.expected,refusedOrdinals,refusedStatuses);
        session.retiredOrdinal=receipt.expected.back();
    }
}
void sealWaitReceipt(Session& session,Barrier reason) {
    requireLive(session);
    if(!session.authoritative) {
        // Record-only CPU session: flush the recorded operations and resolve the
        // unsealed-work flag, so a wait-mode barrier cannot spin on unresolved
        // CPU-owned work. No GPU retirement receipt is required or created.
        flushPending(session);
        session.unsealedBankWork=false;
        return;
    }
    if(asyncRequested() && session.unsealedBankWork && session.waitReceipts.size()>=MaxOperations) {
        session.failed=true;throw std::runtime_error("Resident asynchronous receipt ownership limit reached");
    }
    flushPending(session);session.arbiter->drain();
    // Repeated followers of an unchanged prefix join the existing receipt.
    // Control-only mutated banks still need real sticky-status retirement.
    if(!session.unsealedBankWork)return;
    auto receipt=std::make_shared<WaitReceipt>();
    receipt->cut=session.nextWaitCut;receipt->epoch=session.epoch;receipt->generation=session.bankGeneration;
    receipt->expected=session.submittedOrdinals;
    try {
        receipt->request=fixtureRequested() && waitFixture.retire ?
            waitFixture.retire(reason,session.epoch,session.bankGeneration):
            requestBackendRetirement(reason,session.epoch,session.bankGeneration);
        if(!receipt->request)throw std::runtime_error("Resident retirement request was not owned by the worker");
    } catch(...) {session.failed=true;throw;}
    session.waitReceipts.push_back(std::move(receipt));
    ++session.nextWaitCut;session.submittedOrdinals.clear();session.unsealedBankWork=false;
    if(ps2IoRegLockDepth()!=0)localWaitHandoffs.insert(session.memory);
}
} // namespace

// CPU replay diagnostic capture (external ABI, used by ps2_vu1.cpp recorders
// and the PS2Runtime replay entry). Arming/records/sampling run on the single
// guest thread that performs the recovery replay.
void armReplayCapture() {
    s_residentReplayCapture.diag=ReplayLaunchDiagnostic{};
    s_residentReplayCapture.finalized=false;
    s_residentReplayCapture.armed.store(true,std::memory_order_release);
}
void recordReplayKick(uint32_t, uint32_t vi, uint32_t addr, uint32_t totalBytes, uint32_t tags, bool done) {
    if(!s_residentReplayCapture.armed.load(std::memory_order_acquire))return;
    auto& diag=s_residentReplayCapture.diag;
    if(diag.kicks<sizeof(diag.kick)/sizeof(diag.kick[0])) {
        auto& kick=diag.kick[diag.kicks];
        kick.sourceVi=vi;kick.firstAddr=addr;kick.totalBytes=totalBytes;kick.tags=tags;kick.done=done;
    }
    ++diag.kicks;
}
void recordReplayFinish(uint32_t cycles,uint32_t maxCycles,const VU1State& state,bool ended,bool bounds) {
    if(!s_residentReplayCapture.armed.load(std::memory_order_acquire))return;
    if(s_residentReplayCapture.finalized)return;
    s_residentReplayCapture.finalized=true;
    auto& diag=s_residentReplayCapture.diag;
    diag.executed=cycles;diag.finalPC=state.pc;
    diag.ended=ended;diag.boundsStop=bounds;
    diag.exhausted=!ended&&!bounds&&cycles==maxCycles;
}
void sampleReplayCapture(ReplayLaunchDiagnostic& out) {
    if(!s_residentReplayCapture.armed.exchange(false,std::memory_order_acq_rel)) {
        out=ReplayLaunchDiagnostic{};
        return;
    }
    out=s_residentReplayCapture.diag;
    s_residentReplayCapture.finalized=false;
}

void attachWaitRuntime(PS2Memory& memory,PS2Runtime* runtime) {
    std::lock_guard<std::mutex> lock(sessionsMutex);
    waitRuntimes[&memory]=runtime;
    const auto found=sessions.find(&memory);
    if(found!=sessions.end()) {
        std::lock_guard<std::recursive_mutex> guard(found->second->mutex);
        if(!found->second->waitReceipts.empty())throw std::logic_error("Guest owner changed across a resident wait");
        found->second->waitRuntime=runtime;
    }
}
void setWaitFixtureBackend(WaitFixtureBackend fixture) {
    if(!fixtureRequested())throw std::logic_error("Resident fixture backend is inaccessible in production");
    std::lock_guard<std::mutex> lock(sessionsMutex);
    if(!sessions.empty())throw std::logic_error("Fixture backend changed across a bound bank");
    waitFixture=std::move(fixture);
}
bool waitReleaseEnabled(PS2Memory& memory) {
    if(!waitRequested())return false;
    const auto session=find(memory);if(!session)return false;
    std::lock_guard<std::recursive_mutex> lock(session->mutex);
    requireLive(*session);
    return session->authoritative;
}
void settleResidentWaits(PS2Memory& memory) {
    if(!waitRequested())return;
    const auto session=find(memory);if(!session)return;
    if(ps2IoRegLockDepth()!=0)throw std::logic_error("Resident wait handoff has not left its outermost IO scope");
    for(;;) {
        std::shared_ptr<WaitReceipt> receipt;
        {
            std::lock_guard<std::recursive_mutex> guard(session->mutex);requireLive(*session);
            if(session->waitReceipts.empty())break;
            receipt=session->waitReceipts.front();
        }
        std::vector<Retired> result;
        try {waitOutsideGuest(session,receipt,result);}
        catch(...) {
            std::lock_guard<std::recursive_mutex> guard(session->mutex);session->failed=true;
            throw; // No successful DMA/register/IRQ publication on cancellation.
        }
        {
            std::lock_guard<std::recursive_mutex> guard(session->mutex);requireLive(*session);
            if(receipt->committed)continue; // Another follower retired this shared prefix.
            if(session->waitReceipts.empty() || session->waitReceipts.front()!=receipt)
                throw std::runtime_error("Resident receipt commit overtook a previous prefix");
            try {validateWaitReceipt(*session,*receipt,result);}
            catch(...) {session->failed=true;throw;}
            receipt->committed=true;session->committedWaitCut=receipt->cut;
            session->waitReceipts.pop_front();
        }
    }
    std::vector<std::function<void()>> publish;
    {
        std::lock_guard<std::recursive_mutex> guard(session->mutex);requireLive(*session);
        if(asyncRequested() && session->waitRuntime && session->waitRuntime->isStopRequested()) {
            session->failed=true;throw std::runtime_error("Stopped owner cannot publish DMA success");
        }
        auto &pending=session->waitPublications;
        for(auto it=pending.begin();it!=pending.end();) {
            if(it->first<=session->committedWaitCut) {publish.push_back(std::move(it->second));it=pending.erase(it);}
            else ++it;
        }
    }
    // The real guest scope was reacquired by waitOutsideGuest before callbacks.
    // Each callback owns its exact register values and reacquires short IO.
    for(auto &callback:publish)callback();
    localWaitHandoffs.erase(&memory);
}
bool serviceReadyResidentCompletions(PS2Memory& memory) {
    if(!asyncRequested() || ps2IoRegLockDepth()!=0)return false;
    const auto session=find(memory);if(!session || !session->waitRuntime)return false;
    PS2Runtime::GuestExecutionScope execution(session->waitRuntime);
    if(session->waitRuntime->isStopRequested())return false;
    bool progressed=false;unsigned retired=0;
    // A burst cannot consume an unbounded VBlank/IRQ service interval. Original
    // ordered prefixes remain owned; another wake services the rest.
    constexpr unsigned ServiceBudget=32;
    for(;retired<ServiceBudget;++retired) {
        std::shared_ptr<WaitReceipt> receipt;
        {std::lock_guard<std::recursive_mutex> guard(session->mutex);requireLive(*session);
            if(session->waitReceipts.empty())break;receipt=session->waitReceipts.front();}
        if(!receipt->request->ready())break;
        std::vector<Retired> result;
        try {result=receipt->request->wait();}
        catch(...) {std::lock_guard<std::recursive_mutex> guard(session->mutex);session->failed=true;throw;}
        {std::lock_guard<std::recursive_mutex> guard(session->mutex);requireLive(*session);
            if(receipt->committed)continue;
            if(session->waitReceipts.empty() || session->waitReceipts.front()!=receipt)
                throw std::runtime_error("Ready completion overtook its immutable frontier");
            try {validateWaitReceipt(*session,*receipt,result);}
            catch(...) {session->failed=true;throw;}
            receipt->committed=true;session->committedWaitCut=receipt->cut;session->waitReceipts.pop_front();progressed=true;}
    }
    std::vector<std::function<void()>> publish;bool moreReady=false;
    {std::lock_guard<std::recursive_mutex> guard(session->mutex);requireLive(*session);
        if(session->waitRuntime->isStopRequested()) {session->failed=true;throw std::runtime_error("Stopped owner cannot publish DMA success");}
        for(auto it=session->waitPublications.begin();it!=session->waitPublications.end();) {
            if(it->first<=session->committedWaitCut) {publish.push_back(std::move(it->second));it=session->waitPublications.erase(it);}
            else ++it;
        }
        moreReady=!session->waitReceipts.empty() && session->waitReceipts.front()->request->ready();}
    // FIFO status was validated under the Session mutex. Publish outside that
    // mutex, under restored guest ownership and each callback's short IO scope.
    for(auto &callback:publish)callback();
    if(moreReady)notifyResidentCompletionReady();
    return progressed || !publish.empty();
}
void finishResidentMemoryWrite(PS2Memory& memory) {
    if(!waitRequested() || ps2IoRegLockDepth()!=0 || !localWaitHandoffs.count(&memory))return;
    if(asyncRequested()) {
        const auto session=find(memory);
        if(session && session->waitRuntime && !session->waitRuntime->isStopRequested() &&
           residentCompletionWorkerReady(session->waitRuntime)) {
            // All original completion callbacks are owned now, even if a very
            // fast fence signalled before their registration. Returning here
            // leaves STR/QWC unchanged until a validated persistent dispatch.
            localWaitHandoffs.erase(&memory);notifyResidentCompletionReady();return;
        }
    }
    // Boot before the existing IRQ worker is bound retains synchronous joins;
    // this never starts a new clock or transient completion thread.
    settleResidentWaits(memory);
}
bool deferResidentDmaPublication(PS2Memory& memory,std::function<void()> callback) {
    if(!waitRequested())return false;
    const auto session=find(memory);if(!session)return false;
    std::lock_guard<std::recursive_mutex> guard(session->mutex);requireLive(*session);
    if(!session->authoritative)return false;
    if(!callback)throw std::invalid_argument("Missing owned DMA completion publication");
    const uint64_t cut=session->nextWaitCut-1;
    if(!cut)throw std::runtime_error("Resident DMA completion has no real device receipt");
    if(asyncRequested() && session->waitPublications.size()>=MaxOperations) {
        session->failed=true;throw std::runtime_error("Resident completion publication ownership limit reached");
    }
    localWaitHandoffs.insert(&memory);
    session->waitPublications.emplace_back(cut,std::move(callback));return true;
}
bool fixtureRawIoPeekActive()noexcept {return fixtureRawPeek;}
uint32_t fixtureReadRawDma(PS2Memory& memory,uint32_t address) {
    if(!fixtureRequested() || (address!=0x10009000u && address!=0x10009020u && address!=0x1000e010u))
        throw std::logic_error("Raw DMA fixture inspection is unavailable in production");
    const bool previous=fixtureRawPeek;fixtureRawPeek=true;
    try {const uint32_t value=memory.readIORegister(address);fixtureRawPeek=previous;return value;}
    catch(...) {fixtureRawPeek=previous;throw;}
}
#if defined(_WIN32)
extern "C" __declspec(dllimport) unsigned short __stdcall RtlCaptureStackBackTrace(unsigned long,unsigned long,void**,unsigned long*);
extern "C" __declspec(dllimport) void* __stdcall GetModuleHandleW(const wchar_t*);
#endif
namespace async_probe {
std::atomic<uint64_t> kicks{0},processNs{0},overlapNs{0},gapNs{0};
std::atomic<int64_t> pendingEndNs{0},pendingProcessNs{0};
int64_t nowNs(){return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
// First drain-forcing access after a kick: guest time G since the kick finished; overlap = min(P,G).
std::mutex histMutex;std::unordered_map<uint64_t,uint64_t> firstHist; // (address<<1|write) -> count
void trigger(uint32_t address,bool write){const int64_t end=pendingEndNs.exchange(0,std::memory_order_acq_rel);if(!end)return;
    {std::lock_guard<std::mutex> l(histMutex);++firstHist[(uint64_t(address)<<1)|(write?1u:0u)];}
    {   // One host backtrace per second for the first post-kick access: names the guest function (link map RVAs).
        static std::atomic<int64_t> lastTrace{0};const int64_t t=nowNs();int64_t prev=lastTrace.load();
        if(t-prev>1000000000&&lastTrace.compare_exchange_strong(prev,t)){
            void* frames[24];
#if defined(_WIN32)
            const unsigned n=RtlCaptureStackBackTrace(0,24,frames,nullptr);
            const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
#elif defined(__linux__)
            const unsigned n=static_cast<unsigned>(::backtrace(frames,24));
            Dl_info executable{};
            const auto base=(n&&::dladdr(frames[0],&executable))?reinterpret_cast<uintptr_t>(executable.dli_fbase):uintptr_t(0);
#else
            const unsigned n=0;const uintptr_t base=0;
#endif
            std::fprintf(stderr,"[ASYNC-PROBE] first-after-kick %s %08x stack:",write?"W":"R",address);
            for(unsigned i=0;i<n;++i)std::fprintf(stderr," 0x%llX",(unsigned long long)(reinterpret_cast<uintptr_t>(frames[i])-base));
            std::fprintf(stderr,"\n");}
    }
    const int64_t g=nowNs()-end,p=pendingProcessNs.load(std::memory_order_relaxed);gapNs.fetch_add(uint64_t(g));overlapNs.fetch_add(uint64_t(std::min(g,p)));}
}
void beforeResidentMemoryAccess(PS2Memory& memory,uint32_t address,bool write) {
    // Scratchpad 70003C10 is NOT VIF1 10003C10: masking before region
    // classification made the async probe misidentify normal matrix loads.
    if(ps2IsScratchpadAddress(address))return;
    // Address filter first: this runs on every PS2Memory access, and
    // waitRequested() is a CRT getenv (locked environment scan). Profiled
    // 2026-10-18 as ~21% of the room's guest thread with resident mode off.
    // Both tests are pure, so the order does not change behaviour.
    const uint32_t physical=address&0x1fffffffu;
    if(physical>=0x10000000u)reo_async_vif::beforeAccess(memory,address,write);
    const bool vif=physical>=0x10003c00u && physical<0x10003e00u;
    const bool dma=physical>=0x10009000u && physical<0x10009090u;
    const bool bank=physical>=PS2_VU1_CODE_BASE && physical<PS2_VU1_DATA_BASE+DataBytes;
    const bool csr=write && physical>=0x12001000u && physical<0x12001008u;
    {   // REO_ASYNC_PROBE=1: per-second counts of accesses an async VIF1/VU1 worker would have to drain on.
        static const bool probe=[]{const char* v=std::getenv("REO_ASYNC_PROBE");return v&&*v=='1';}();
        if(probe){
            static std::atomic<uint64_t> c[8]{};static std::atomic<int64_t> last{0};
            const bool gifReg=physical>=0x10003000u&&physical<0x10003100u;
            const bool gifDma=physical>=0x1000a000u&&physical<0x1000a090u;
            const bool gsPriv=physical>=0x12000000u&&physical<0x12002000u;
            if(vif)c[write?1:0].fetch_add(1,std::memory_order_relaxed);
            if(dma)c[write?3:2].fetch_add(1,std::memory_order_relaxed);
            if(bank)c[4].fetch_add(1,std::memory_order_relaxed);
            if(gifReg)c[5].fetch_add(1,std::memory_order_relaxed);
            if(gifDma&&write)c[6].fetch_add(1,std::memory_order_relaxed);
            if(gsPriv)c[7].fetch_add(1,std::memory_order_relaxed);
            if(vif||dma||bank||gifReg||gifDma||gsPriv){
                if(!(dma&&!write)&&!(vif&&write)&&!(physical==0x10003c00u&&!write))async_probe::trigger(physical,write); // VIF reg writes: queueable in order // CHCR/MADR/QWC reads see values published at kick
                const int64_t now=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
                int64_t prev=last.load(std::memory_order_relaxed);
                if(now-prev>=1000&&last.compare_exchange_strong(prev,now)){
                    uint64_t v[8];for(int i=0;i<8;++i)v[i]=c[i].exchange(0);
                    std::fprintf(stderr,"[ASYNC-PROBE] kicks=%llu processMs=%.1f gapMs=%.1f overlapMs=%.1f\n",(unsigned long long)async_probe::kicks.exchange(0),
                        async_probe::processNs.exchange(0)/1e6,async_probe::gapNs.exchange(0)/1e6,async_probe::overlapNs.exchange(0)/1e6);
                    {std::lock_guard<std::mutex> l(async_probe::histMutex);
                        for(const auto& e:async_probe::firstHist)std::fprintf(stderr,"[ASYNC-PROBE] first-after-kick %s %08x x%llu\n",(e.first&1)?"W":"R",uint32_t(e.first>>1),(unsigned long long)e.second);
                        async_probe::firstHist.clear();}
                    std::fprintf(stderr,"[ASYNC-PROBE] vifR=%llu vifW=%llu vif1dmaR=%llu vif1dmaW=%llu vu1mem=%llu gifReg=%llu gifDmaW=%llu gsPriv=%llu\n",
                        (unsigned long long)v[0],(unsigned long long)v[1],(unsigned long long)v[2],(unsigned long long)v[3],
                        (unsigned long long)v[4],(unsigned long long)v[5],(unsigned long long)v[6],(unsigned long long)v[7]);}
            }
        }
    }
    if(!vif && !dma && !bank && !csr)return;
    if(!waitRequested())return;
    // Same-thread parser messages can follow an ordered FLUSH receipt while
    // parsing the owned DMA. External Memory entries reach here before IO.
    if(ps2IoRegLockDepth()!=0)return;
    if(csr)barrier(memory,Barrier::Reset);
    else settleResidentWaits(memory);
}

} // namespace reo_resident_live

namespace reo_resident_live {
FirstEntryVuFrontier prepareFirstEntryVuFrontierOnEe(PS2Runtime& runtime){
    if(reo_parent_natural::currentRuntime()!=&runtime||!reo_parent_natural::currentContext()||!ps2ActualGuestExecutionDepth(&runtime)||ps2IoRegLockDepth()!=0u)
        throw std::logic_error("First VU frontier must retain the actual current EE outside IO");
    auto session=find(runtime.memory());if(!session)throw std::runtime_error("First graphics entry has no actual registered resident VU session");
    {std::lock_guard<std::recursive_mutex> lock(session->mutex);requireLive(*session);
      if(session->waitRuntime!=&runtime||session->firstEntryPending)throw std::runtime_error("First VU frontier has a foreign/pending EE source");
      sealWaitReceipt(*session,Barrier::GuestRead);session->firstEntryPending=true;}
    // Existing real retirement requests are reused and committed in order.
    // Every guest-lock level stays held; the GS owner never needs that lock.
    for(;;){std::shared_ptr<WaitReceipt> receipt;
        {std::lock_guard<std::recursive_mutex> lock(session->mutex);requireLive(*session);if(session->waitReceipts.empty())break;receipt=session->waitReceipts.front();}
        auto result=receipt->request->wait();
        {std::lock_guard<std::recursive_mutex> lock(session->mutex);requireLive(*session);
          if(receipt->committed||session->waitReceipts.empty()||session->waitReceipts.front()!=receipt)throw std::runtime_error("First VU frontier retirement changed under held EE");
          validateWaitReceipt(*session,*receipt,result);receipt->committed=true;session->committedWaitCut=receipt->cut;session->waitReceipts.pop_front();}}
    std::lock_guard<std::recursive_mutex> lock(session->mutex);requireLive(*session);
    // Deferred IRQ/DMA callbacks are serviced later under the normal genuine
    // guest completion path; no callback may rewrite this first-entry Context.
    FirstEntryVuFrontier frontier{session->epoch,session->bankGeneration,{}};
    if(!session->authoritative){
        if(session->coldSent||session->pending||!session->submittedOrdinals.empty())throw std::runtime_error("CPU first VU bank already entered a GPU prefix");
        auto cold=std::make_shared<ColdBank>();std::memcpy(cold->state.data(),&runtime.vu1().state(),StateBytes);
        if(!runtime.memory().getVU1Data())throw std::runtime_error("Missing actual first VU data");
        std::memcpy(cold->data.data(),runtime.memory().getVU1Data(),DataBytes);
        std::memcpy(cold->row.data(),runtime.memory().vif1_regs.row,16);std::memcpy(cold->column.data(),runtime.memory().vif1_regs.col,16);
        cold->cycle=runtime.memory().vif1_regs.cycle;cold->mode=runtime.memory().vif1_regs.mode;cold->mask=runtime.memory().vif1_regs.mask;
        frontier.cold=std::move(cold);
    }else if(!session->coldSent)throw std::runtime_error("Existing GPU VU authority lacks actual cold submission");
    return frontier;
}
void completeFirstEntryVuFrontierOnEe(PS2Runtime& runtime,const FirstEntryVuFrontier& frontier){
    auto session=find(runtime.memory());if(!session||!ps2ActualGuestExecutionDepth(&runtime))throw std::runtime_error("First-entry completion lost actual EE/VU owner");
    std::lock_guard<std::recursive_mutex> lock(session->mutex);requireLive(*session);
    if(!session->firstEntryPending||session->epoch!=frontier.epoch||session->bankGeneration!=frontier.generation||session->waitRuntime!=&runtime)
        throw std::runtime_error("First-entry completion changed its genuine VU frontier");
    if(frontier.cold){if(session->authoritative||session->coldSent)throw std::runtime_error("First-entry CPU VU cold bank was already consumed");
        session->cold=frontier.cold;session->literalCommands=std::make_unique<LiteralCommands>(frontier.cold->cycle,frontier.cold->mode);}
    else if(!session->authoritative||!session->coldSent)throw std::runtime_error("First-entry completion lost existing GPU VU authority");
    session->authoritative=true;session->coldSent=true;session->firstEntryPending=false;
}
void failFirstEntryVuFrontierOnEe(PS2Runtime& runtime)noexcept{
    try{auto session=find(runtime.memory());if(session){std::lock_guard<std::recursive_mutex> lock(session->mutex);session->failed=true;}}catch(...){}
}
}

// Called after a VIF1 kick finished its synchronous processing (REO_ASYNC_PROBE only).
void reoAsyncProbeKickDone(uint64_t processNs) noexcept {
    reo_resident_live::async_probe::kicks.fetch_add(1);reo_resident_live::async_probe::processNs.fetch_add(processNs);
    reo_resident_live::async_probe::pendingProcessNs.store(int64_t(processNs));
    reo_resident_live::async_probe::pendingEndNs.store(reo_resident_live::async_probe::nowNs(),std::memory_order_release);
}
