#include "gs_backend_route.h"
#include <stdexcept>
#include <limits>
#include <utility>

namespace gs_backend_bridge {
namespace {
thread_local uint8_t path = 3;
std::mutex factoryMutex;
Factory factory;
}
uint8_t currentPath() { return path; }
PathScope::PathScope(uint8_t value) : previous_(path) {
    if (value < 1 || value > 3) throw std::invalid_argument("Invalid GIF path");
    path = value;
}
PathScope::~PathScope() { path = previous_; }
void registerFactory(Factory value) { std::lock_guard<std::mutex> l(factoryMutex); factory = std::move(value); }
Factory registeredFactory() { std::lock_guard<std::mutex> l(factoryMutex); return factory; }
bool Route::start(Choice choice, const Init& init, Factory make, std::string& reason) {
    stop();
    std::lock_guard<std::mutex> lock(mutex_);
    error_.clear(); vramSize_ = init.vramSize; state_ = State::Software;
    reason.clear();
    if (choice == Choice::Software) return false;
    std::unique_ptr<Backend> candidate;
    try {
        if (!init.vram || init.vramSize != 4u * 1024u * 1024u)
            throw std::invalid_argument("GS backend requires 4 MiB initial VRAM");
        if (!make) throw std::runtime_error("paraLLEl backend factory is not registered");
        candidate = make();
        if (!candidate) throw std::runtime_error("GS backend factory returned null");
        if (!candidate->init(init, reason)) {
            if (reason.empty()) reason = "GS backend initialization returned false";
            candidate->close(); return false;
        }
        reason.clear();
        backend_ = std::move(candidate); state_ = State::Accelerated;
        return true;
    } catch (const std::exception& e) { reason = e.what(); }
    catch (...) { reason = "GS backend initialization failed"; }
    if (candidate) candidate->close();
    return false;
}
void Route::stop() noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    if (backend_) { backend_->close(); backend_.reset(); }
    state_ = State::Stopped;
}
State Route::state() const { return state_.load(std::memory_order_acquire); }
std::string Route::failure() const { std::lock_guard<std::mutex> l(mutex_); return error_; }
bool Route::gif(uint8_t p, const uint8_t* data, size_t size) {
    return execute([&](Backend& b) {
        if (p < 1 || p > 3 || !data || !size || (size & 15u)) throw std::invalid_argument("Unaligned GIF payload");
        b.rawGif(p, data, size);
    });
}
bool Route::reg(uint8_t r, uint64_t value) { return execute([&](Backend& b) { b.directRegister(r, value); }); }
bool Route::privileged(uint32_t offset, uint8_t width, uint64_t input) {
    return execute([&](Backend& b) {
        if ((width != 1 && width != 2 && width != 4 && width != 8) || (offset & (width-1u)))
            throw std::invalid_argument("Unaligned privileged GS store");
        b.privilegedWrite(offset, width, input);
    });
}
bool Route::reset() { return execute([](Backend& b) { b.reset(); }); }
void validateCaptureFrame(const Capture& c, const Frame& out) {
    if (out.width > 4096 || out.height > 4096)
        throw std::runtime_error("Invalid GPU capture dimensions");
    if (!out.resident) {
        if (out.rgba.size() != size_t(out.width) * out.height * 4u)
            throw std::runtime_error("Invalid GPU host capture payload");
    } else {
        const auto& r = *out.resident;
        if (!r.valid() || !out.rgba.empty() || r.width != out.width || r.height != out.height ||
            r.tick != c.tick || r.epoch != c.epoch || r.displayFbp != out.displayFbp || r.sourceFbp != out.sourceFbp)
            throw std::runtime_error("Invalid GPU resident capture metadata");
    }
}
bool Route::capture(const Capture& c, Frame& out) {
    return execute([&](Backend& b) {
        out = b.capture(c); out.tick = c.tick;
        validateCaptureFrame(c,out);
    });
}
bool Route::exportVram(size_t offset, uint8_t* dst, size_t bytes) {
    return execute([&](Backend& b) {
        if (!dst || offset > vramSize_ || bytes > vramSize_ - offset)
            throw std::out_of_range("GPU VRAM readback bounds");
        b.exportVram(offset, dst, bytes);
    });
}
bool Route::readTransfer(uint8_t* dst, uint32_t bytes, uint32_t& count) {
    return execute([&](Backend& b) {
        if (!dst && bytes) throw std::invalid_argument("Null transfer destination");
        count = b.readTransfer(dst, bytes);
        if (count > bytes) throw std::runtime_error("Oversized GPU FIFO readback");
    });
}
bool Route::clear(uint32_t c, uint32_t rgba, bool current, bool& result) {
    return execute([&](Backend& b) { result = b.clearContext(c, rgba, current); });
}
bool Route::flush() { return execute([](Backend& b) { b.flush(); }); }
bool Route::residentParentControl(const std::function<void(reo_parent_natural::ControlTarget&)>& call) {
    if(!call)throw std::invalid_argument("Missing actual parent owner work");
    return execute([&](Backend& owner){owner.residentParentControl(call);});
}
bool Route::residentEnqueue(const reo_resident_live::Batch& batch) {
    return execute([&](Backend& owner){owner.residentEnqueue(batch);});
}
bool Route::residentRetire(reo_resident_live::Barrier reason,uint64_t epoch,uint64_t generation,std::vector<reo_resident_live::Retired>& result) {
    return execute([&](Backend& owner){result=owner.residentRetire(reason,epoch,generation);});
}
bool Route::residentReadData(uint32_t offset,uint8_t* destination,uint32_t bytes) {
    return execute([&](Backend& owner){owner.residentReadData(offset,destination,bytes);});
}
bool Route::residentReadControls(uint32_t offset,uint8_t* destination,uint32_t bytes) {
    return execute([&](Backend& owner){owner.residentReadControls(offset,destination,bytes);});
}
bool Route::residentImportHandoff(reo_resident_live::Handoff& handoff) {
    return execute([&](Backend& owner){owner.residentImportHandoff(handoff);});
}
bool Route::residentExportHandoff(reo_resident_live::Handoff& handoff) {
    return execute([&](Backend& owner){owner.residentExportHandoff(handoff);});
}
bool Route::residentPrepareGsReset(uint64_t epoch) {
    return execute([&](Backend& owner){owner.residentPrepareGsReset(epoch);});
}
bool Route::residentRetainFailedLaunch(std::vector<reo_resident_live::RetainedLaunchFailure>& out) {
    return execute([&](Backend& owner){owner.residentRetainFailedLaunch(out);});
}
void Route::heldReport(size_t& bytes, size_t& items) {
    std::lock_guard<std::mutex> lock(mutex_);
    bytes = 0; items = 0;
    if (state_ != State::Accelerated || !backend_) return;
    try {
        // An accelerated backend that parks submitted work behind a SIGNAL
        // must report it here exactly; reporting zero while holding work
        // would hide ownership from the runtime accounting.
        bytes = backend_->heldGifBytes();
        items = backend_->heldGifCount();
    } catch (const std::exception& e) { error_ = e.what(); state_ = State::Failed; throw; }
    catch (...) { error_ = "GPU backend held-work report failed"; state_ = State::Failed; throw; }
}
} // namespace gs_backend_bridge

namespace gs_backend_bridge {
bool Route::residentFirstEntry(const std::shared_ptr<const reo_parent_natural::ColdEntry>& capture){return execute([&](Backend& owner){owner.residentFirstEntry(capture);});}
}
