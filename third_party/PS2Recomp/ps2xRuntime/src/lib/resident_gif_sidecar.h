#pragma once
#include <cstdint>
#include <functional>
class GifArbiter;
namespace reo_resident_live {
// Private source-level typed queue. GifArbiter's public header/layout stays exact.
void armArbiter(GifArbiter&);
void disarmArbiter(GifArbiter&)noexcept;
void submitResidentPath1(GifArbiter&,std::function<void()>);
void submitMoviePath3(GifArbiter&,bool image,
    std::function<void(const std::function<void(const uint8_t*,uint32_t)>&)>);
}
