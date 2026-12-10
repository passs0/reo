#pragma once
#include "literal_command_provenance.h"
#include "ordered_stream_hints.h"
namespace reo_resident_live {
inline std::shared_ptr<const OrderedStreamHint> describeOrderedStream(const LiteralCommands& commands,
                          uint32_t top,const LiteralEffect& effect,bool resume) {
    if(!resume||effect.type!=LiteralEffect::Type::Strip)return {};
    const uint32_t rawCount=effect.echo[4]&32767u;
    if(!rawCount||rawCount>256)return {};
    std::array<uint8_t,16> raw{};if(!commands.read(top,raw.data(),1))return {};
    uint32_t selector=0;std::memcpy(&selector,raw.data(),4);selector&=65535u;
    if(selector!=1&&selector!=2)return {};
    auto hint=std::make_shared<OrderedStreamHint>();hint->selector=selector;hint->inputCount=rawCount;
    hint->exactRawTop=true;hint->exactRawTag=true;return hint;
}
// Non39 hints are diagnostic source facts for a genuine complete-GPU boundary,
// never an array admission. TOP facts retain the existing invalidation policy.
}
