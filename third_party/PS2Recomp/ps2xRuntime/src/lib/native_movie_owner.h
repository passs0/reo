#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>

// Private same-GS-owner transport. No D3D/Vulkan types, guest pointers,
// extra graphics worker, scheduling clock or decoded RAM shadow enter Runtime.
namespace reo_movie_owner {
class Target {
public:
    virtual ~Target()=default;
    virtual uint64_t epoch()const noexcept=0;
    virtual const void* deviceIdentity()const noexcept=0;
    virtual void requireHealthy()const=0;
    virtual void stop()noexcept=0;
    virtual void runControl(const std::function<void(Target&)>&)=0;
};
class Request {
public:
    virtual ~Request()=default;
    virtual bool ready()const noexcept=0;
    virtual void wait()=0;
};
// Backend creates/withdraws the real same-Device service in serialized init /
// close / RESET. The registration never creates a synthetic movie completion.
void installActualOwner(const std::shared_ptr<Target>&);
void retireActualOwner(const std::shared_ptr<Target>&)noexcept;
bool actualOwnerAvailable()noexcept;
bool onActualOwnerThread()noexcept;
// The caller retains immutable arguments/results, releases EE ownership while
// waiting, and publishes guest integer controls only after reacquiring it.
// Retained compressed bytes count against the existing bounded GS FIFO.
std::shared_ptr<Request> request(uint64_t epoch,size_t retainedBytes,bool publishesDrawing,
                               const std::function<void(Target&)>&);
}
