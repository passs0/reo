#pragma once
#include <cstdint>
#include <cstddef>
class PS2Memory;
struct R5900Context;
// Private, serialized-owner diagnostics. No public runtime or generated EE ABI.
class PoseOriginScope {
public:
 PoseOriginScope(PS2Memory&,R5900Context*,uint32_t,uint32_t) noexcept;
 ~PoseOriginScope();
 PoseOriginScope(const PoseOriginScope&)=delete;
 PS2Memory* memory=nullptr;R5900Context* context=nullptr;
 uint32_t requestedAddress=0,requestedValue=0,preDma[7]{};
private: PoseOriginScope* previous=nullptr;
};
class PoseOriginStreamScope {
public:
 PoseOriginStreamScope(const uint8_t*,uint32_t,uint32_t,uint32_t,const uint32_t* =nullptr) noexcept;
 ~PoseOriginStreamScope();
 PoseOriginStreamScope(const PoseOriginStreamScope&)=delete;
 const uint8_t* data=nullptr;uint32_t bytes=0,carry=0,pendingCode=0;
 const uint32_t* cursor=nullptr;
 uint32_t initialVifRegisters[23]{};
private: PoseOriginStreamScope* previous=nullptr;
};
// Invoke only for an actually observed QuantizationNaN refusal, before fallback.
void ps2PoseOriginCapture(uint32_t kind,uint32_t attempt,const void* event,size_t eventBytes,
 const void* vuState,size_t stateBytes,const uint8_t* vuData,size_t dataBytes) noexcept;
