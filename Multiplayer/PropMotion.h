#pragma once

#include "NorthlightTypes.h"

namespace lan {

struct PropMotionHeader {
    uint32_t level, tick;
    uint16_t poseCount, topologySize;
    uint32_t pickupSize;
};

struct PropMotionSample {
    uint64_t id, archetype;
    NLPxPose pose;
    uint32_t tick, chunkHash;
    uint16_t chunk, bodyCount, layer, reserved;
    uint32_t topology;
};

enum LaunchPhase : uint8_t { launchCleared, launchHeld, launchReleased, launchCancelled };

struct LaunchNotice {
    uint64_t id, archetype;
    uint32_t serial, tick, topology, chunkHash;
    uint16_t chunk;
    LaunchPhase phase;
    uint8_t reserved[5];
};
static_assert(sizeof(LaunchNotice) == 40);

struct LaunchPickupHint {
    LaunchNotice body;
    float cameraRotation[4], cameraPosition[3];
};
static_assert(sizeof(LaunchPickupHint) == 72);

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
void applyPropMotion(void* scene);
bool installLaunchPrediction();
void sampleLaunchInput(const NLCharacterInputFrame& input);
void cancelLaunchPrediction();
void previewMeleeImpulse(const unsigned char* request);
uint32_t writePropMotion(unsigned peer, unsigned char* target, size_t capacity);
void readPropMotion(const unsigned char* data, uint32_t size);

}
