#pragma once

#include "NorthlightTypes.h"

namespace lan {

struct PropMotionHeader {
    uint32_t level, tick;
    uint16_t poseCount, topologySize;
};

struct PropMotionSample {
    uint64_t id, archetype;
    NLPxPose pose;
    uint32_t tick, chunkHash;
    uint16_t chunk, bodyCount, layer, reserved;
    uint32_t topology;
};

struct TopologyHeader {
    uint64_t id, archetype;
    uint32_t tick, layout;
    uint16_t bodyCount, chunkCount;
    uint32_t resourceChunks;
};

static_assert(sizeof(PropMotionSample) == 64);
constexpr unsigned propMotionPage = 32;

void beginServerPropMotion(uint32_t level);
void beginClientPropMotion();
void clearPropMotion();
void trackServerProp(uint64_t id);
void capturePropMotion();
void applyPropMotion();
uint32_t writePropMotion(unsigned peer, unsigned char* target, size_t capacity);
void readPropMotion(const unsigned char* data, uint32_t size);

}
