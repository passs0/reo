#pragma once
#include "resident_vif_commands.h"
#include <functional>
#include <memory>
namespace Vulkan {class Device;}
namespace ParallelGS {class GSInterface;}
namespace reo_resident_live {
// Constructed INSIDE ParallelBackend with its actual Device and GSInterface.
// No second Vulkan context, borrowed foreign buffers or Route reentry.
using OwnerFactory=std::function<std::unique_ptr<SemanticOwner>(Vulkan::Device&,ParallelGS::GSInterface&)>;
struct OwnerConfig {
    bool enabled=false;
    // Must remain false for current bounded2EA owner: AD events, variable
    // clipping packets,64e and byte-write coherence are explicitly absent.
    bool fullProtocolCoverage=false;
    // Actual first upload only; every VU launch still requires complete Registry.
    bool authenticColdComponentEnrollment=false;
    OwnerFactory factory;
};
}
