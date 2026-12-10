#include "resident_wait_integration.h"
// Insert after gsBackendControl definition in copied ps2_gs_gpu.cpp.
// All symbols below share that TU's existing GS FIFO/Route/epoch owner.
namespace reo_resident_live {
uint64_t currentGsEpoch(){return gsPrivCurrentEpoch();}
namespace {
class QueuedResidentRetirement final:public BackendRetirementRequest {
    std::shared_ptr<GsBackendReply> reply_;
    std::shared_ptr<std::vector<Retired>> results_;
public:
    QueuedResidentRetirement(std::shared_ptr<GsBackendReply> reply,std::shared_ptr<std::vector<Retired>> results)
        :reply_(std::move(reply)),results_(std::move(results)) {}
    bool ready()const noexcept override {return reply_->done.load(std::memory_order_acquire);}
    std::vector<Retired> wait()override {
        if(!reply_->done.load(std::memory_order_acquire)) {
            std::unique_lock<std::mutex> guard(g_gsAsync.m);
            g_gsAsync.drained.wait(guard,[&]{return g_gsAsync.stopping || reply_->done.load(std::memory_order_acquire);});
        }
        if(!reply_->done.load(std::memory_order_acquire))throw std::runtime_error("Resident retirement cancelled before worker completion");
        if(reply_->error)std::rethrow_exception(reply_->error);
        return *results_; // Immutable actual metadata; concurrent followers share it.
    }
};
}
std::shared_ptr<BackendRetirementRequest> requestBackendRetirement(Barrier reason,uint64_t epoch,uint64_t generation) {
    if(t_isGsWorker || !gsThreadEnabled())throw std::logic_error("Resident CPU wait requires the separate GS owner");
    auto reply=std::make_shared<GsBackendReply>();
    auto results=std::make_shared<std::vector<Retired>>();
    auto work=[reply,results,reason,epoch,generation] {
        const GsBackendEpochScope scope(epoch);
        try {
            if(epoch!=gsPrivCurrentEpoch())throw std::runtime_error("Resident wait request crossed RESET epoch");
            if(!g_backendRoute.residentRetire(reason,epoch,generation,*results))
                throw std::runtime_error("Resident wait request has no active semantic owner");
        } catch(...) {reply->error=std::current_exception();}
        reply->done.store(true,std::memory_order_release);g_gsAsync.drained.notify_all();
        // No Memory/Runtime pointer is captured by the GS worker. This only
        // wakes the existing owner; actual register/IRQ publication is later.
        notifyResidentCompletionReady();
    };
    std::unique_lock<std::mutex> guard(g_gsAsync.m);
    // Enqueue owns the existing exact frontier and cannot block an IO/session
    // holder. Capacity refusal is terminal and never fakes DMA completion.
    if(g_gsAsync.stopping)throw std::runtime_error("Resident wait request cancelled before FIFO admission");
    if(!FifoReservation::residentRoom(g_gsAsync.queuedBytes,g_gsAsync.residentOwnedBytes,16u))
        throw std::runtime_error("Resident completion receipt cannot fit the bounded GS FIFO");
    if(!g_gsAsync.started) {g_gsAsync.started=true;g_gsAsync.worker=std::thread(gsWorkerMain,g_gsInstance);}
    GsQueueItem item;item.epoch=epoch;item.isPacket=false;item.control=std::move(work);item.chargedControlBytes=16u;
    item.residentReserved=true;g_gsAsync.residentOwnedBytes+=16u;
    ++g_gsAsync.enqueued;g_gsAsync.queuedBytes+=16u;g_gsAsync.queue.push_back(std::move(item));
    guard.unlock();g_gsAsync.work.notify_one();
    return std::make_shared<QueuedResidentRetirement>(std::move(reply),std::move(results));
}

void queueBackendBatch(std::shared_ptr<const Batch> batch) {
    if(!batch)throw std::invalid_argument("Null resident command batch");
    validate(*batch);
    if(!gs_backend_bridge::active() || !gsThreadEnabled())
        throw std::runtime_error("Resident VIF requires the existing accelerated GS worker");
    const size_t charge=16u+batch->payloadBytes+batch->operations.size()*sizeof(Operation)+
        (batch->cold?sizeof(ColdBank):0u);
    if(charge>kGsQueueMaxBytes)throw std::overflow_error("Resident GS command charge exceeds bounded FIFO");
    auto work=[batch] {
        // RESET cancellation must fail explicitly. No stale launch may run on
        // a new GS/VU bank merely because it reached the worker later.
        if(batch->epoch!=gsPrivCurrentEpoch())throw std::runtime_error("Resident VIF command crossed GS RESET epoch");
        if(!g_backendRoute.residentEnqueue(*batch))throw std::runtime_error("Resident backend owner unavailable");
    };
    if(t_isGsWorker) {work();return;}
    std::unique_lock<std::mutex> lock(g_gsAsync.m);
    const bool reserved=residentWaitSpaceEnabled();
    if(reserved) {
        if(!FifoReservation::residentRoom(g_gsAsync.queuedBytes,g_gsAsync.residentOwnedBytes,charge))
            throw std::runtime_error("Owned resident input exceeds its bounded FIFO reservation");
    } else g_gsAsync.drained.wait(lock,[&]{return g_gsAsync.stopping || charge<=kGsQueueMaxBytes-g_gsAsync.queuedBytes;});
    if(g_gsAsync.stopping)throw std::runtime_error("Resident GS command cancelled before queue ownership");
    if(!g_gsAsync.started) {
        g_gsAsync.started=true;g_gsAsync.worker=std::thread(gsWorkerMain,g_gsInstance);
    }
    GsQueueItem item;item.epoch=batch->epoch;item.isPacket=false;
    item.control=std::move(work);item.chargedControlBytes=charge;item.residentReserved=reserved;
    if(reserved)g_gsAsync.residentOwnedBytes+=charge;
    ++g_gsAsync.enqueued;g_gsAsync.queuedBytes+=charge;
    // Resident rendering must participate in the existing display marker
    // serials; otherwise unchanged-display coalescing can hide new geometry.
    bool hasLaunch=false;for(const auto& operation:batch->operations)hasLaunch|=operation.kind==Kind::Launch;
    if(hasLaunch){++g_gsAsync.drawingSerial;g_gsAsync.lastDrawingMark=g_gsAsync.enqueued;}
    g_gsAsync.queue.push_back(std::move(item));lock.unlock();g_gsAsync.work.notify_one();
}
std::vector<Retired> retireBackend(Barrier reason,uint64_t epoch,uint64_t generation) {
    auto result=std::make_shared<std::vector<Retired>>();
    const bool completed=gsBackendControl([reason,epoch,generation,result] {
        if(epoch!=gsPrivCurrentEpoch())throw std::runtime_error("Stale resident VIF retirement epoch");
        if(!g_backendRoute.residentRetire(reason,epoch,generation,*result))
            throw std::runtime_error("Resident VIF retirement owner unavailable");
    });
    if(!completed)throw std::runtime_error("Resident VIF device retirement cancelled");
    return std::move(*result);
}
void readBackendData(uint32_t offset,uint8_t* destination,uint32_t bytes) {
    if(!destination || !bytes || offset>=DataBytes || bytes>DataBytes-offset)
        throw std::out_of_range("Explicit guest VU read bounds");
    auto owned=std::make_shared<std::vector<uint8_t>>(bytes);
    const bool completed=gsBackendControl([offset,bytes,owned] {
        if(!g_backendRoute.residentReadData(offset,owned->data(),bytes))
            throw std::runtime_error("Resident VU bank read owner unavailable");
    });
    if(!completed)throw std::runtime_error("Explicit guest VU bank read cancelled");
    std::memcpy(destination,owned->data(),bytes);
}
void readBackendControls(uint32_t offset,uint8_t* destination,uint32_t bytes) {
    if(!destination || !bytes || offset>=48 || bytes>48-offset)throw std::out_of_range("Explicit VIF control read bounds");
    auto owned=std::make_shared<std::vector<uint8_t>>(bytes);
    const bool completed=gsBackendControl([offset,bytes,owned] {
        if(!g_backendRoute.residentReadControls(offset,owned->data(),bytes))
            throw std::runtime_error("Resident VIF control read owner unavailable");
    });
    if(!completed)throw std::runtime_error("Explicit VIF control read cancelled");
    std::memcpy(destination,owned->data(),bytes);
}
// Explicit synchronous CPU<->GPU ownership handoff. Both run through the
// existing gsBackendControl frontier (the GS owner worker executes the device
// copy and its fence wait; the guest thread only blocks on the completion
// condition, releasing no ownership it did not already hold). Handoff storage
// is shared-owned because on worker cancellation the callback may still run
// after the caller resumes — the same rule as every wrapper above.
void importBackendHandoff(Handoff& handoff) {
    auto owned=std::make_shared<Handoff>(handoff);
    const bool completed=gsBackendControl([owned] {
        if(owned->epoch!=gsPrivCurrentEpoch())throw std::runtime_error("Resident handoff crossed GS RESET epoch");
        if(!g_backendRoute.residentImportHandoff(*owned))
            throw std::runtime_error("Resident handoff owner unavailable");
    });
    if(!completed)throw std::runtime_error("Resident CPU->GPU handoff cancelled");
}
// Retained PRE-LAUNCH snapshot readback for verifier-rejection recovery. Same
// ownership rule as the handoff wrappers: the GS owner worker executes the
// device copy and its fence wait; the guest thread only blocks on the
// completion frontier. Exactly-once inside the owner.
void retainFailedLaunchBackend(std::vector<RetainedLaunchFailure>& out) {
    auto owned=std::make_shared<std::vector<RetainedLaunchFailure>>();
    const bool completed=gsBackendControl([owned] {
        if(!g_backendRoute.residentRetainFailedLaunch(*owned))
            throw std::runtime_error("Resident retained-snapshot owner unavailable");
    });
    if(!completed)throw std::runtime_error("Resident retained-snapshot readback cancelled");
    out=std::move(*owned);
}
void exportBackendHandoff(Handoff& handoff) {    auto owned=std::make_shared<Handoff>();
    owned->epoch=handoff.epoch;owned->bankGeneration=handoff.bankGeneration;
    const bool completed=gsBackendControl([owned] {
        if(owned->epoch!=gsPrivCurrentEpoch())throw std::runtime_error("Resident handoff crossed GS RESET epoch");
        if(!g_backendRoute.residentExportHandoff(*owned))
            throw std::runtime_error("Resident handoff owner unavailable");
    });
    if(!completed)throw std::runtime_error("Resident GPU->CPU handoff cancelled");
    handoff=std::move(*owned);
}
} // namespace reo_resident_live
