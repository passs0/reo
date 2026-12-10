#pragma once
#include <cstdint>
namespace reo_resident_live {
// Immutable private raw-source facts, assigned before append() snapshots the
// launch. No numerical VU output or predicted completion appears here.
struct OrderedStreamHint {
    uint32_t selector=0,inputCount=0;
    bool exactRawTop=false,exactRawTag=false;
};
}
