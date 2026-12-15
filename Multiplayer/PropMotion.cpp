#include "MultiplayerInternal.h"
#include "PropMotion.h"
#include <intrin.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace lan {
namespace {

constexpr unsigned bodyLimit = 16384, hashSize = 2 * bodyLimit;
constexpr unsigned historySize = 8, playoutDelay = 1, maxMotionGap = 4;
constexpr unsigned topologyLimit = 512, fractureBodies = 48, fractureChunks = 192;
constexpr size_t dynamicCollisionTable = 0x5BD6E8;
constexpr Byte kinematicFlag = 1, targetForQueriesFlag = 2;

// CollisionPackageState's recorded transforms, mode bits and chunk groups.
// The package itself keeps a separate copy of the live actor membership.
struct RecordedCollision {
    Byte reserved[96];
    NLVector current;
    Byte beforePrevious[24];
    NLVector previous;
    Byte beforeKinematic[8];
    NLVector kinematic;
    size_t modeCount;
    Byte beforeOffsets[16];
    NLVector offsets;
    Byte beforeChunks[24];
    NLVector chunks;
};
static_assert(offsetof(RecordedCollision, chunks) == 272 && offsetof(RecordedCollision, kinematic) == 176);

struct TopologyBody {
    NLPxPose pose;
    uint16_t end, layer;
};

struct Topology {
    TopologyHeader header;
    TopologyBody bodies[fractureBodies];
    uint16_t offsets[fractureBodies];
    uint16_t chunks[fractureChunks];
};
static_assert(sizeof(TopologyHeader) == 32 && sizeof(TopologyBody) == 32);

struct BodyIndex {
    struct Key {
        uint64_t id;
        uint16_t chunk;
    };
    Key keys[bodyLimit];
    unsigned slots[hashSize];
    unsigned count;

    unsigned findOrAdd(uint64_t id, uint16_t chunk, bool add = true)
    {
        unsigned slot = (unsigned)((id >> 14) + 31u * chunk) & (hashSize - 1);
        while (slots[slot]) {
            unsigned index = slots[slot] - 1;
            if (keys[index].id == id && keys[index].chunk == chunk)
                return index;
            slot = (slot + 1) & (hashSize - 1);
        }
        if (!add || count == bodyLimit)
            return bodyLimit;
        keys[count] = {id, chunk};
        slots[slot] = count + 1;
        return count++;
    }

    void clear()
    {
        memset(slots, 0, sizeof(slots));
        count = 0;
    }
};

struct ServerBody {
    PropMotionSample sample;
    uint32_t seen, fast;
    unsigned propIndex;
    bool moved, hadFastMotion, asleep;
};

struct ClientBody {
    PropMotionSample history[historySize];
    const TopologyHeader* topology;
    unsigned next, count;
};

struct PropPages {
    unsigned fast, moving, settled, baseline, recentTopology, oldTopology;
    uint32_t lastOldTopology;
};

SRWLOCK serverLock = SRWLOCK_INIT, clientLock = SRWLOCK_INIT;
BodyIndex registeredProps, serverIndex, clientIndex;
ServerBody serverBodies[bodyLimit];
ClientBody clientBodies[bodyLimit];
uint32_t layouts[bodyLimit];
unsigned propTopologies[bodyLimit];
Topology serverTopologies[topologyLimit], clientTopologies[topologyLimit];
unsigned serverTopologyCount, clientTopologyCount;
PropPages pages[playerLimit];
uint32_t serverLevel, serverTick, clientLevel, priorClientLevel, receivedTick, viewTick;
bool captured, receiving, playing;

constexpr unsigned launchResults = 4, launchResultTicks = 60, launchReleaseTicks = 8;
constexpr unsigned previewSteps = 2;
constexpr float pickupLift[] = {0.015f, 0.045f, 0.10f, 0.17f, 0.24f};
constexpr unsigned pickupPlayoutTicks = 18;
// Forecast only two fixed steps. Keep their endpoint while the native
// input queue and buffered prop stream catch up, instead of restoring the hold.
constexpr ULONGLONG previewTime = 450, pickupPlayoutTime = 900, blendTime = 50;
constexpr size_t linearVelocitySlot = 0xCDCE50, launchVelocityReturn = 0x0C0291;
constexpr size_t meshPoseSlot = 0x58C8A8, meshPoseReturn = 0x12028C;
using MeshPose = NLTransform* (*)(const NLCollisionPackage*, NLTransform*, float);
using SetVelocity = void (*)(NLCollisionPackage*, int, const float*);
SetVelocity originalSetVelocity;
bool launchPrediction, launchTrace;
std::atomic<uint64_t> previewRenderBody;

LaunchNotice serverHold, serverResults[launchResults], clientHold, clientResults[launchResults];
LaunchPickupHint serverPickup, clientPickup;
uint32_t holdSerial, holdClearTick, clientHoldTick, lastInput, usedHold;
uint32_t pickupHintTick;
ULONGLONG holdReceived, pickupHintReceived;
bool releaseWritten, sawInput, launchDown;

struct LaunchShape {
    int type;
    float halfExtents[3];
};

struct LaunchPreview {
    LaunchNotice hold;
    float camera[4], eye[3], direction[3], gravity[3];
    NLVec3 offsets[previewSteps + 1], lastOffset, lastMesh;
    LaunchShape bounds;
    NLVec3 centerOffset;
    float pickupY;
    unsigned steps;
    uint32_t input, priorHold;
    ULONGLONG started, blending;
    uint8_t pickupTeleport;
    bool drawn, stopped, receivedPose, pickup, pickupCancelled;
};
LaunchPreview preview;

struct MeleePreview {
    LaunchNotice body;
    NLVec3 origin, direction;
    float reach;
};
MeleePreview meleePreview[8];
unsigned meleeCount;
std::atomic<ULONGLONG> meleeStarted;
constexpr ULONGLONG meleeRise = 65, meleeHold = 165, meleeEnd = 240;

bool later(uint32_t a, uint32_t b)
{
    return (int32_t)(a - b) > 0;
}

NLDynamicCollision* propCollision(NLEntity* entity)
{
    NLComponent* component = entity ? componentWithTable(entity, coreImage + dynamicCollisionTable) : nullptr;
    return component ? (NLDynamicCollision*)component->instance : nullptr;
}

NLCollisionPackage* livePackage(NLDynamicCollision* collision)
{
    NLCollisionPackage* package = collision ? collision->package : nullptr;
    return package && package->inScene && package->owner && package->resource ? package : nullptr;
}

void* dynamicActor(const NLCollisionPackage* package, unsigned body)
{
    void* actor = ((void**)package->bodies.data)[body];
    return *(const uint16_t*)((const Byte*)actor + 8) == 6 ? actor : nullptr; // PxRigidDynamic
}

const void* const* actorMethods(const void* actor)
{
    return *(const void* const* const*)actor;
}

NLPxPose actorPose(const void* actor)
{
    NLPxPose pose;
    using GetPose = NLPxPose* (*)(const void*, NLPxPose*);
    ((GetPose)actorMethods(actor)[20])(actor, &pose);
    return pose;
}

Byte rigidFlags(const void* actor)
{
    Byte flags;
    ((Byte* (*)(const void*, Byte*))actorMethods(actor)[47])(actor, &flags);
    return flags;
}

bool sleeping(const void* actor)
{
    return ((bool (*)(const void*))actorMethods(actor)[62])(actor);
}

NLTransform transform(const NLPxPose& pose)
{
    NLTransform result{};
    memcpy(result.rotation, pose.rotation, sizeof(pose.rotation));
    memcpy(result.position, pose.position, sizeof(pose.position));
    return result;
}

float rotationDot(const float* a, const float* b)
{
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2] + a[3]*b[3];
}

float distanceSquared(const float* a, const float* b)
{
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x*x + y*y + z*z;
}

bool nearPose(const NLPxPose& pose, const float* position, const float* rotation)
{
    if (!(distanceSquared(pose.position, position) <= 1e-8f))
        return false;
    float sign = rotationDot(pose.rotation, rotation) < 0 ? -1.0f : 1.0f;
    float error = 0;
    for (unsigned i = 0; i < 4; i++) {
        float delta = pose.rotation[i] - sign * rotation[i];
        error += delta * delta;
    }
    return error < 1e-8f;
}

uint32_t bodyChunks(const NLCollisionPackage* package, int body, uint16_t* first)
{
    using ChunkCount = size_t (*)(const void*, int);
    using Chunks = const uint16_t* (*)(const void*, int);
    size_t count = ((ChunkCount)(physicsImage + 0x0049C0))(package->state, body);
    const uint16_t* chunks = ((Chunks)(physicsImage + 0x0049A0))(package->state, body);
    *first = UINT16_MAX;
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < count; i++) {
        *first = min(*first, chunks[i]);
        hash = (hash ^ chunks[i]) * 16777619u;
    }
    return hash;
}

uint16_t bodyLayer(const NLCollisionPackage* package, int body)
{
    using GetLayer = uint16_t (*)(const NLCollisionPackage*, int);
    return ((GetLayer)(physicsImage + 0x087AA0))(package, body);
}

void setBodyLayer(NLCollisionPackage* package, int body, uint16_t layer)
{
    ((void (*)(NLCollisionPackage*, int, uint16_t))(physicsImage + 0x0879A0))(package, body, layer);
}

uint32_t resourceChunks(const NLCollisionPackage* package)
{
    return ((const NLVector*)((const Byte*)package->resource + 80))->count;
}

uint32_t topologyHash(unsigned bodyCount, const uint16_t* offsets, unsigned chunkCount, const uint16_t* chunks)
{
    uint32_t hash = (2166136261u ^ bodyCount) * 16777619u;
    for (unsigned i = 0; i < bodyCount; i++)
        hash = (hash ^ offsets[i]) * 16777619u;
    for (unsigned i = 0; i < chunkCount; i++)
        hash = (hash ^ chunks[i]) * 16777619u;
    return hash;
}

uint32_t topologyHash(const NLCollisionPackage* package)
{
    const NLVector& offsets = package->bodyChunkOffsets;
    const NLVector& chunks = package->chunks;
    return topologyHash(offsets.count, (const uint16_t*)offsets.data, chunks.count, (const uint16_t*)chunks.data);
}

void traceLaunch(const char* event, const LaunchNotice& notice, uint32_t tick,
                 uint32_t input = 0, float error = 0)
{
    if (!launchTrace)
        return;
    LARGE_INTEGER qpc;
    QueryPerformanceCounter(&qpc);
    char message[220];
    sprintf_s(message, "Launch %s serial=%u prop=%016llx chunk=%u tick=%u input=%u qpc=%lld error=%.4f",
              event, notice.serial, notice.id, notice.chunk, tick, input, qpc.QuadPart, error);
    logMessage(message);
}

bool sameBody(const LaunchNotice& a, const LaunchNotice& b)
{
    return a.id == b.id && a.archetype == b.archetype && a.topology == b.topology &&
           a.chunk == b.chunk && a.chunkHash == b.chunkHash;
}

bool sameBody(const LaunchNotice& a, const PropMotionSample& s)
{
    return s.bodyCount == 1 && a.id == s.id && a.archetype == s.archetype &&
           a.topology == s.topology && a.chunk == s.chunk && a.chunkHash == s.chunkHash;
}

LaunchNotice launchBody(const NLCollisionPackage* package)
{
    LaunchNotice result{};
    if (package && package->inScene && package->resource && package->owner && package->owner->state &&
        package->bodies.count == 1 && package->bodyChunkOffsets.count == 1 &&
        !((bool (*)(const NLCollisionPackage*))(physicsImage + 0x086D40))(package)) {
        const NLEntity* entity = package->owner->state;
        const uint64_t id = entity->globalID & ~serverOwner;
        result.chunkHash = bodyChunks(package, 0, &result.chunk);
        if (propOrActorID(id) && result.chunk < resourceChunks(package)) {
            result.id = id;
            result.archetype = entity->archetypeID;
            result.topology = topologyHash(package);
        }
    }
    return result;
}

const NLLaunchAbility* guestLaunchAbility()
{
    NLEntity* guest = avatarForSlot(serverOwner, 1);
    return guest ? (const NLLaunchAbility*)componentWithTable(guest, image + 0xCFE830) : nullptr;
}

const NLRigidBody* launchRigid(const NLLaunchObject* object)
{
    return ((const NLRigidBody* (*)(NLEntity*))(image + 0x097030))(
        serverEntity(object->rigidBodyHandle));
}

bool launchStateDiffers(const void* owner, size_t stateID)
{
    const void* state = at<const void* (*)(const void*)>(0xCE0810)((const Byte*)owner + 64);
    return at<bool (*)(const void*, const void*)>(0xCE0CE0)(state, image + stateID);
}

const NLCollisionPackage* guestHeldPackage(const NLLaunchAbility* ability)
{
    if (!ability)
        return nullptr;
    const auto* objects = (const NLLaunchObject* const*)ability->launchObjects.data;
    const NLCollisionPackage* held = nullptr;
    for (unsigned i = 0; i < ability->launchObjects.count; i++) {
        const NLLaunchObject* object = objects[i];
        if (!object->rigidBodyHandle || object->playerHandle != ability->component.owner->instanceHandle ||
            (launchStateDiffers(object, 0x116D7C8) && launchStateDiffers(object, 0x116D7CC)))
            continue;
        if (held)
            return nullptr;
        const NLRigidBody* rigid = launchRigid(object);
        if (!rigid || rigid->bodyIndex != 0 || !rigid->package || rigid->package->bodies.count != 1)
            return nullptr;
        if (!dynamicActor(rigid->package, 0))
            return nullptr;
        held = rigid->package;
    }
    return held;
}

LaunchPickupHint capturePickupHint(const NLLaunchAbility* ability)
{
    if (!ability || launchStateDiffers(ability, 0x116A4C8))
        return {};
    const auto* object = ability->primaryObject;
    if (!object || object->character || !object->rigidBodyHandle)
        return {};
    const auto* rigid = launchRigid(object);
    if (!rigid || rigid->bodyIndex != 0)
        return {};
    LaunchPickupHint hint{};
    hint.body = launchBody(rigid->package);
    if (!hint.body.id || !dynamicActor(rigid->package, 0) ||
        registeredProps.findOrAdd(hint.body.id, 0, false) == bodyLimit)
        return {};
    // The idle selector already resolved the world object. Keep its camera
    // so the guest can discard the hint when its aim has moved on.
    const auto* selector = (const NLTargetSelector*)componentWithTable(ability->component.owner, image + 0xD82698);
    if (!selector || !validRotation(selector->camera.rotation) || !validPosition(selector->camera.position))
        return {};
    const float* q = selector->camera.rotation;
    hint.cameraRotation[0] = q[3];
    memcpy(hint.cameraRotation + 1, q, 3 * sizeof(float));
    memcpy(hint.cameraPosition, selector->camera.position, sizeof(hint.cameraPosition));
    hint.body.tick = serverTick;
    return hint;
}

bool guestLaunched(const NLCollisionPackage* package, int body)
{
    const auto* ability = guestLaunchAbility();
    if (!ability)
        return false;
    const auto* objects = (const NLLaunchObject* const*)ability->launchObjects.data;
    for (unsigned i = 0; i < ability->launchObjects.count; i++) {
        const NLLaunchObject* object = objects[i];
        if (!object->rigidBodyHandle || object->playerHandle != ability->component.owner->instanceHandle ||
            launchStateDiffers(object, 0x116D858))
            continue;
        const NLRigidBody* rigid = launchRigid(object);
        if (rigid && rigid->package == package && rigid->bodyIndex == body)
            return true;
    }
    return false;
}

void finishLaunch(LaunchPhase phase)
{
    LaunchNotice result = serverHold;
    result.phase = phase;
    result.tick = serverTick;
    serverResults[result.serial % launchResults] = result;
    serverHold.phase = launchCleared;
    holdClearTick = serverTick;
    traceLaunch(phase == launchReleased ? "released" : "cancelled", result, serverTick);
}

void captureLaunch()
{
    if (!originalSetVelocity)
        return;
    const auto* ability = guestLaunchAbility();
    const LaunchPickupHint candidate = capturePickupHint(ability);
    if (candidate.body.id && !sameBody(candidate.body, serverPickup.body))
        traceLaunch("pickup-candidate", candidate.body, serverTick);
    serverPickup = candidate;
    LaunchNotice held = launchBody(guestHeldPackage(ability));
    if (held.id && registeredProps.findOrAdd(held.id, 0, false) == bodyLimit)
        held = {};
    if (releaseWritten) {
        finishLaunch(launchReleased);
        releaseWritten = false;
        // The native state can still be charging when observed in this tick.
        return;
    }
    bool pending = serverHold.serial && serverResults[serverHold.serial % launchResults].serial != serverHold.serial;
    if (held.id && (!pending || serverHold.phase != launchHeld || !sameBody(held, serverHold))) {
        if (pending)
            finishLaunch(launchCancelled);
        if (++holdSerial == 0)
            ++holdSerial;
        held.serial = holdSerial;
        held.tick = serverTick;
        held.phase = launchHeld;
        serverHold = held;
        traceLaunch("held", held, serverTick);
    } else if (!held.id && pending) {
        if (serverHold.phase == launchHeld) {
            serverHold.phase = launchCleared;
            holdClearTick = serverTick;
        } else if (serverTick - holdClearTick >= launchReleaseTicks) {
            finishLaunch(launchCancelled);
        }
    }
}

void releaseVelocity(NLCollisionPackage* package, int body, const float* velocity)
{
    originalSetVelocity(package, body, velocity);
    if (_ReturnAddress() != image + launchVelocityReturn || body != 0 ||
        !validPosition(velocity) || velocity[0]*velocity[0] + velocity[1]*velocity[1] + velocity[2]*velocity[2] <= 1e-6f)
        return;
    if (!guestLaunched(package, body))
        return;
    AcquireSRWLockExclusive(&serverLock);
    if (serverLevel && serverHold.serial && !releaseWritten &&
        serverResults[serverHold.serial % launchResults].serial != serverHold.serial &&
        sameBody(serverHold, launchBody(package))) {
        releaseWritten = true;
        traceLaunch("native-velocity", serverHold, serverTick);
    }
    ReleaseSRWLockExclusive(&serverLock);
}

void captureTopology(unsigned prop, const NLEntity* entity, const NLCollisionPackage* package, uint32_t layout)
{
    unsigned count = package->bodyChunkOffsets.count, chunks = package->chunks.count;
    unsigned index = propTopologies[prop];
    if (count > fractureBodies || chunks > fractureChunks || (!index && serverTopologyCount == topologyLimit))
        return;
    // Initial intact packages are already created from the same asset. Send
    // the complete local restore data when Northlight splits a package.
    using Broken = bool (*)(const NLCollisionPackage*);
    if (!index && !layouts[prop] && count && !((Broken)(physicsImage + 0x086D40))(package))
        return;

    Topology topology{};
    const auto* offsets = (const uint16_t*)package->bodyChunkOffsets.data;
    for (unsigned i = 0; i < count; i++) {
        NLPxPose pose = actorPose(((void* const*)package->bodies.data)[i]);
        if (!validPosition(pose.position) || !validRotation(pose.rotation))
            return;
        topology.bodies[i] = {pose, (uint16_t)(i + 1 == count ? chunks : offsets[i + 1]), bodyLayer(package, i)};
    }
    if (chunks)
        memcpy(topology.chunks, package->chunks.data, chunks * sizeof(uint16_t));
    topology.header = {entity->globalID & ~serverOwner, entity->archetypeID, serverTick, layout,
                       (uint16_t)count, (uint16_t)chunks, resourceChunks(package)};
    serverTopologies[index ? index - 1 : serverTopologyCount] = topology;
    if (!index)
        propTopologies[prop] = ++serverTopologyCount;
}

void captureBody(unsigned prop, const NLEntity* entity, NLCollisionPackage* package, unsigned body,
                 const NLTransformComponent* const* players)
{
    void* actor = dynamicActor(package, body);
    if (!actor)
        return;
    PropMotionSample sample{};
    sample.id = entity->globalID & ~serverOwner;
    sample.archetype = entity->archetypeID;
    sample.bodyCount = (uint16_t)package->bodies.count;
    sample.topology = layouts[prop];
    sample.chunkHash = bodyChunks(package, body, &sample.chunk);
    if (sample.chunk == UINT16_MAX)
        return;
    sample.pose = actorPose(actor);
    if (!validPosition(sample.pose.position) || !validRotation(sample.pose.rotation))
        return;
    sample.layer = bodyLayer(package, body);
    unsigned index = serverIndex.findOrAdd(sample.id, sample.chunk);
    if (index == bodyLimit)
        return;
    ServerBody& state = serverBodies[index];
    state.seen = serverTick;
    state.propIndex = prop;
    const PropMotionSample& old = state.sample;
    const bool asleep = sleeping(actor);
    const bool justSettled = old.id && !state.asleep && asleep;
    state.asleep = asleep;
    if (!justSettled && old.id && old.archetype == sample.archetype && old.topology == sample.topology && old.layer == sample.layer &&
        memcmp(&old.pose, &sample.pose, sizeof(sample.pose)) == 0)
        return;
    state.moved |= old.id != 0 || !asleep;
    if (justSettled || (!old.id && propTopologies[prop]) || (old.id && old.topology != sample.topology)) {
        state.hadFastMotion = true;
        state.fast = serverTick;
    } else if (old.id && !asleep) {
        bool nearby = false;
        for (unsigned slot = 0; slot < playerLimit; slot++)
            nearby |= players[slot] && distanceSquared(sample.pose.position, players[slot]->world.position) < 64.0f;
        // A nearby grab starts with small pose changes. Give it the same
        // send cadence as fast-moving bodies elsewhere in the scene.
        if (distanceSquared(sample.pose.position, old.pose.position) > (nearby ? 1e-6f : 0.0025f) ||
            fabsf(rotationDot(sample.pose.rotation, old.pose.rotation)) < (nearby ? 0.999997f : 0.9997f)) {
            state.hadFastMotion = true;
            state.fast = serverTick;
        }
    }
    sample.tick = serverTick;
    state.sample = sample;
}

enum Priority { baseline, settled, moving, fast };

unsigned writePage(Byte* output, unsigned budget, unsigned& cursor, Priority priority)
{
    unsigned sent = 0;
    const unsigned count = serverIndex.count;
    for (unsigned i = 0; i < count && sent < budget; i++) {
        const ServerBody& state = serverBodies[cursor];
        if (++cursor == count)
            cursor = 0;
        const bool recent = state.moved && serverTick - state.sample.tick <= historySize && state.seen == serverTick;
        Priority lane = state.moved ? settled : baseline;
        if (recent)
            lane = state.hadFastMotion && serverTick - state.fast <= historySize ? fast : moving;
        if (lane != priority ||
            state.sample.topology != layouts[state.propIndex])
            continue;
        memcpy(output + sent++ * sizeof(state.sample), &state.sample, sizeof(state.sample));
    }
    return sent;
}

unsigned writeTopology(Byte* data, size_t room, unsigned& cursor, bool recent)
{
    for (unsigned i = 0; i < serverTopologyCount; i++) {
        const Topology& topology = serverTopologies[cursor];
        if (++cursor == serverTopologyCount)
            cursor = 0;
        const TopologyHeader& header = topology.header;
        if ((serverTick - header.tick <= historySize) != recent)
            continue;
        size_t bodyBytes = header.bodyCount * sizeof(TopologyBody), chunkBytes = header.chunkCount * sizeof(uint16_t);
        size_t bytes = sizeof(header) + bodyBytes + chunkBytes;
        if (room < bytes)
            continue;
        memcpy(data, &header, sizeof(header));
        memcpy(data + sizeof(header), topology.bodies, bodyBytes);
        memcpy(data + sizeof(header) + bodyBytes, topology.chunks, chunkBytes);
        return (unsigned)bytes;
    }
    return 0;
}

void readTopology(const Byte* data, unsigned size, uint32_t latestTick)
{
    Topology snapshot;
    TopologyHeader& header = snapshot.header;
    if (size < sizeof(header))
        return;
    memcpy(&header, data, sizeof(header));
    size_t bodyBytes = header.bodyCount * sizeof(TopologyBody), chunkBytes = header.chunkCount * sizeof(uint16_t);
    if (!propOrActorID(header.id) || later(header.tick, latestTick) ||
        header.bodyCount > fractureBodies || header.chunkCount > fractureChunks ||
        size != sizeof(header) + bodyBytes + chunkBytes ||
        (header.bodyCount == 0) != (header.chunkCount == 0) || header.chunkCount > header.resourceChunks)
        return;
    memcpy(snapshot.bodies, data + sizeof(header), bodyBytes);
    memcpy(snapshot.chunks, data + sizeof(header) + bodyBytes, chunkBytes);

    unsigned end = 0;
    for (unsigned i = 0; i < header.bodyCount; i++) {
        const TopologyBody& body = snapshot.bodies[i];
        if (body.end <= end || body.end > header.chunkCount || body.layer >= 32 ||
            !validPosition(body.pose.position) || !validRotation(body.pose.rotation))
            return;
        snapshot.offsets[i] = (uint16_t)end;
        end = body.end;
    }
    if (end != header.chunkCount || topologyHash(header.bodyCount, snapshot.offsets, header.chunkCount, snapshot.chunks) != header.layout)
        return;
    for (unsigned i = 0; i < header.chunkCount; i++) {
        if (snapshot.chunks[i] >= header.resourceChunks)
            return;
        for (unsigned j = 0; j < i; j++)
            if (snapshot.chunks[j] == snapshot.chunks[i])
                return;
    }

    unsigned i = 0;
    while (i < clientTopologyCount && clientTopologies[i].header.id != header.id)
        i++;
    if (i == clientTopologyCount) {
        if (i == topologyLimit)
            return;
        clientTopologyCount++;
        for (unsigned body = 0; body < clientIndex.count; body++)
            if (clientIndex.keys[body].id == header.id)
                clientBodies[body].topology = &clientTopologies[i].header;
    } else if (!later(header.tick, clientTopologies[i].header.tick)) {
        return;
    }
    Topology& result = clientTopologies[i];
    result.header = header;
    memcpy(result.bodies, snapshot.bodies, bodyBytes);
    memcpy(result.offsets, snapshot.offsets, header.bodyCount * sizeof(uint16_t));
    memcpy(result.chunks, snapshot.chunks, chunkBytes);
}

bool reserveRecorded(NLVector& vector, unsigned count, size_t elementSize, size_t alignment)
{
    if (count <= vector.capacity)
        return true;
    void* memory = allocateGameMemory(count * elementSize, alignment);
    if (!memory)
        return false;
    if (vector.count)
        memcpy(memory, vector.data, vector.count * elementSize);
    if (vector.data && !(vector.flags & 2))
        deleteGameMemory(vector.data);
    vector.data = memory;
    vector.capacity = count;
    vector.flags &= ~0xAu;
    return true;
}

void applyTopology(const Topology& snapshot)
{
    const TopologyHeader& header = snapshot.header;
    if (later(header.tick, viewTick))
        return;
    NLEntity* entity = entityForID(header.id | clientOwner);
    if (!entity || entity->archetypeID != header.archetype)
        return;
    NLDynamicCollision* collision = propCollision(entity);
    NLCollisionPackage* package = livePackage(collision);
    if (!package || package->owner->state != entity || resourceChunks(package) != header.resourceChunks)
        return;
    if (topologyHash(package) == header.layout)
        return;

    unsigned count = header.bodyCount, chunks = header.chunkCount;
    RecordedCollision& state = *(RecordedCollision*)package->state;
    unsigned words = (count + 63) / 64;
    if (!reserveRecorded(state.current, count, sizeof(NLTransform), 16) ||
        !reserveRecorded(state.previous, count, sizeof(NLTransform), 16) ||
        !reserveRecorded(state.kinematic, words, sizeof(uint64_t), 8) ||
        !reserveRecorded(state.offsets, count, sizeof(uint16_t), 2) ||
        !reserveRecorded(state.chunks, chunks, sizeof(uint16_t), 2))
        return;
    for (unsigned i = 0; i < count; i++) {
        NLTransform pose = transform(snapshot.bodies[i].pose);
        ((NLTransform*)state.current.data)[i] = pose;
        ((NLTransform*)state.previous.data)[i] = pose;
    }
    if (count)
        memcpy(state.offsets.data, snapshot.offsets, count * sizeof(uint16_t));
    if (chunks)
        memcpy(state.chunks.data, snapshot.chunks, chunks * sizeof(uint16_t));
    if (words)
        memset(state.kinematic.data, 0xff, words * sizeof(uint64_t));
    state.current.count = state.previous.count = state.offsets.count = count;
    state.chunks.count = chunks;
    state.kinematic.count = words;
    state.modeCount = count;

    // Retail compares the recorded chunk groups against the live package,
    // inserts the replacement actors and rebuilds the bone map.
    callCoreMethod(0x11FA00, collision);
    for (unsigned i = 0; i < package->bodies.count && i < count; i++) {
        void* actor = dynamicActor(package, i);
        if (actor && !(rigidFlags(actor) & kinematicFlag))
            ((void (*)(NLCollisionPackage*, int))(physicsImage + 0x08B0F0))(package, i);
        setBodyLayer(package, i, snapshot.bodies[i].layer);
    }
    callCoreMethod(0x11E650, collision);
}

NLPxPose poseBetween(const PropMotionSample& from, const PropMotionSample& to, uint32_t tick)
{
    float fraction = (float)(tick - from.tick) / (float)(to.tick - from.tick);
    NLPxPose pose;
    for (unsigned i = 0; i < 3; i++)
        pose.position[i] = from.pose.position[i] + fraction * (to.pose.position[i] - from.pose.position[i]);
    float sign = rotationDot(from.pose.rotation, to.pose.rotation) < 0 ? -1.0f : 1.0f;
    for (unsigned i = 0; i < 4; i++)
        pose.rotation[i] = from.pose.rotation[i] + fraction * (sign * to.pose.rotation[i] - from.pose.rotation[i]);
    float scale = 1.0f / sqrtf(rotationDot(pose.rotation, pose.rotation));
    for (float& value : pose.rotation)
        value *= scale;
    return pose;
}

void applyBody(const PropMotionSample& sample, const NLPxPose& pose)
{
    NLEntity* entity = entityForID(sample.id | clientOwner);
    if (!entity || entity->archetypeID != sample.archetype)
        return;
    NLDynamicCollision* collision = propCollision(entity);
    NLCollisionPackage* package = livePackage(collision);
    if (!package || package->bodies.count != sample.bodyCount || package->owner->state != entity ||
        sample.chunk >= resourceChunks(package) ||
        topologyHash(package) != sample.topology)
        return;
    using FindBody = int (*)(const NLCollisionPackage*, uint16_t);
    int body = ((FindBody)(physicsImage + 0x08BF50))(package, sample.chunk);
    if ((unsigned)body >= package->bodies.count)
        return;
    uint16_t first;
    if (bodyChunks(package, body, &first) != sample.chunkHash || first != sample.chunk)
        return;
    void* actor = dynamicActor(package, body);
    if (!actor)
        return;

    // Both views follow the same authoritative body. Their solvers must
    // not integrate it on top of the received trajectory.
    Byte flags = rigidFlags(actor);
    bool wasKinematic = (flags & kinematicFlag) != 0;
    if (!wasKinematic)
        ((void (*)(NLCollisionPackage*, int))(physicsImage + 0x08B0F0))(package, body);
    if (bodyLayer(package, body) != sample.layer)
        setBodyLayer(package, body, sample.layer);

    using ReadPose = NLTransform* (*)(const NLCollisionPackage*, NLTransform*, int);
    using WritePose = void (*)(NLCollisionPackage*, int, const NLTransform*);
    NLTransform current, previous;
    ((ReadPose)(physicsImage + 0x004AE0))(package, &current, body);
    ((ReadPose)(physicsImage + 0x004AB0))(package, &previous, body);
    NLPxPose live = actorPose(actor);
    bool move = !wasKinematic || !nearPose(pose, live.position, live.rotation) ||
        !nearPose(pose, current.position, current.rotation);
    if (wasKinematic && !move) {
        NLPxPose pending;
        if (((bool (*)(const void*, NLPxPose*))actorMethods(actor)[55])(actor, &pending))
            move = !nearPose(pose, pending.position, pending.rotation);
    }
    if (move) {
        // The controller sweeps run before simulate consumes the target.
        // Let this actor's scene queries use that same target.
        if (!(flags & targetForQueriesFlag))
            ((void (*)(void*, unsigned, bool))actorMethods(actor)[45])(actor, targetForQueriesFlag, true);
        NLTransform next = transform(pose);
        ((WritePose)(physicsImage + 0x088640))(package, body, &next);
    }
    if (move || !nearPose(pose, previous.position, previous.rotation)) {
        // The native variable update interpolates this pair and applies the
        // package's body-to-mesh offset. Collapse the pair when motion stops.
        ((WritePose)(physicsImage + 0x088D60))(package, body, &current);
        callCoreMethod(0x11E790, collision);
    }
}

void playBody(const ClientBody& state)
{
    const PropMotionSample* next = nullptr;
    for (unsigned i = 1; i <= state.count; i++) {
        const PropMotionSample& sample = state.history[(state.next + historySize - i) % historySize];
        if (later(sample.tick, viewTick)) {
            next = &sample;
            continue;
        }
        bool beforeTopology = state.topology && later(state.topology->tick, sample.tick);
        if (beforeTopology && !later(state.topology->tick, viewTick))
            return;
        NLPxPose pose = sample.pose;
        if (next && next->tick - sample.tick <= maxMotionGap && next->archetype == sample.archetype &&
            next->topology == sample.topology && next->layer == sample.layer &&
            (!beforeTopology || later(state.topology->tick, next->tick)))
            pose = poseBetween(sample, *next, viewTick);
        applyBody(sample, pose);
        return;
    }
}

struct LaunchIgnore {
    const void* const* vtable;
    const NLCollisionPackage* package;
    const NLEntity* avatar;
    bool lifting;
};

struct LaunchQueryContact {
    const void* const* owners[2];
    NLVec3 point;
    float fraction;
    NLVec3 normal;
    uint32_t reserved;
    const NLCollisionPackage* package;
};
static_assert(offsetof(LaunchQueryContact, package) == 0x30);

bool ignoreLaunchEntity(const LaunchIgnore* ignore, const LaunchQueryContact* hit)
{
    // The query callback also supplies the hit actor's CollisionPackage.
    if (hit->package == ignore->package)
        return true;
    // Let an upward lift leave its support. Use the penetration normal,
    // not PhysX's default opposite-ray normal for initial overlaps.
    if (ignore->lifting && hit->fraction <= 0 && hit->normal.y > 0.9f)
        return true;
    for (const auto* object : hit->owners) {
        if (object && (object[1] == ignore->package->owner->state || object[1] == ignore->avatar))
            return true;
    }
    return false;
}

bool launchSweep(void* scene, const NLCollisionPackage* package, NLEntity* avatar, const LaunchShape& shape,
                 const NLVec3& first, const NLVec3& last, NLPhysicsQueryHit& hit, bool lifting = false)
{
    const auto* stock = (const void* const*)(physicsImage + 0x139B18);
    const void* methods[] = {stock[0], stock[1], (const void*)ignoreLaunchEntity};
    LaunchIgnore ignore{methods, package, avatar, lifting};
    struct QueryFilter {
        int layer, group;
        uint8_t flags[8];
        const void* ignore;
    };
    const int group = at<int (*)(NLEntity*)>(0xCDC430)(avatar);
    const QueryFilter filter{44, group, {1}, &ignore}; // native Launch's collision filter
    constexpr float identity[] = {1, 0, 0, 0};
    using Sweep = bool (*)(void*, const LaunchShape*, const NLVec3*, const float*, const NLVec3*,
                           const QueryFilter*, NLPhysicsQueryHit*, bool, bool);
    return ((Sweep)(physicsImage + 0x052150))(scene, &shape, &first, identity, &last, &filter, &hit, lifting, false);
}

bool previewBlocked(void* scene, const NLCollisionPackage* package, NLEntity* avatar,
                    const NLVec3& first, const NLVec3& last)
{
    const auto& d = preview.centerOffset;
    const NLVec3 from{first.x + d.x, first.y + d.y, first.z + d.z};
    const NLVec3 to{last.x + d.x, last.y + d.y, last.z + d.z};
    NLPhysicsQueryHit hit{};
    if (!launchSweep(scene, package, avatar, preview.bounds, from, to, hit, preview.pickup))
        return false;
    if (launchTrace) {
        char message[256];
        using Lookup = const NLEntity* (*)(void*, uint32_t);
        const auto* contact = at<Lookup>(0xCE0CA0)(at<void**>(0xCE0CB8)[0], hit.entityHandle);
        const auto* half = preview.bounds.halfExtents;
        sprintf_s(message, "Launch contact serial=%u held=%08x entity=%08x body=%08x id=%016llx fraction=%.4f "
                  "origin=%.3f,%.3f,%.3f half=%.3f,%.3f,%.3f point=%.3f,%.3f,%.3f",
                  preview.hold.serial, package->owner->state->instanceHandle, hit.entityHandle, hit.bodyHandle,
                  contact ? contact->globalID : 0, hit.fraction, from.x, from.y, from.z,
                  half[0], half[1], half[2], hit.contactPosition.x, hit.contactPosition.y, hit.contactPosition.z);
        logMessage(message);
    }
    return true;
}

bool propPreviewBounds(const NLCollisionPackage* package, const float* rotation, LaunchShape& box, NLVec3& center)
{
    void* actor = dynamicActor(package, 0);
    if (!actor)
        return false;
    float bounds[2][3];
    ((void (*)(void*, void*, float))actorMethods(actor)[9])(actor, bounds, 1.01f);
    const NLPxPose live = actorPose(actor);
    float radiusSq = 0;
    for (unsigned i = 0; i < 3; i++) {
        float extent = fmaxf(fabsf(bounds[0][i] - live.position[i]), fabsf(bounds[1][i] - live.position[i]));
        radiusSq += extent * extent;
    }
    if (!(radiusSq > 0 && radiusSq < 6.25f))
        return false;
    // Expand the actor's current box to cover the displayed rotation.
    float cosine = rotationDot(live.rotation, rotation);
    float margin = 2 * sqrtf(radiusSq * fmaxf(0, 1 - cosine*cosine));
    box.type = 3; // PxBoxGeometry
    for (unsigned i = 0; i < 3; i++)
        box.halfExtents[i] = 0.5f * (bounds[1][i] - bounds[0][i]) + margin;
    center = {
        0.5f * (bounds[0][0] + bounds[1][0]) - live.position[0],
        0.5f * (bounds[0][1] + bounds[1][1]) - live.position[1],
        0.5f * (bounds[0][2] + bounds[1][2]) - live.position[2],
    };
    return true;
}

bool seedFlight(void* scene, const NLCollisionPackage* package, NLEntity* avatar, const float* origin)
{
    const float* q = preview.camera; // sampled input is wxyz
    const NLVec3 forward{2 * (q[1]*q[3] + q[0]*q[2]), 2 * (q[2]*q[3] - q[0]*q[1]),
                         1 - 2 * (q[1]*q[1] + q[2]*q[2])};
    const NLVec3 eye{preview.eye[0], preview.eye[1], preview.eye[2]};
    NLVec3 target{eye.x + 40*forward.x, eye.y + 40*forward.y, eye.z + 40*forward.z};
    NLPhysicsQueryHit hit{};
    constexpr LaunchShape aimRay{0, {0.001f, 0, 0}}; // PxSphereGeometry
    if (launchSweep(scene, package, avatar, aimRay, eye, target, hit))
        target = hit.position;
    float direction[] = {target.x - origin[0], target.y - origin[1], target.z - origin[2]};
    float length = sqrtf(distanceSquared(&target.x, origin));
    if (!(length > 0.1f && length < 60) ||
        direction[0]*forward.x + direction[1]*forward.y + direction[2]*forward.z < 0.25f*length)
        return false;
    for (unsigned i = 0; i < 3; i++)
        preview.direction[i] = direction[i] / length;
    ((void (*)(void*, float*))(physicsImage + 0x02F20))(scene, preview.gravity);
    return true;
}

void clearPreview(const char* reason)
{
    if (reason)
        traceLaunch(reason, preview.hold, viewTick, preview.input);
    preview = {};
    previewRenderBody = 0;
}

NLVec3 blendOffset(const float* mesh, ULONGLONG elapsed)
{
    const auto& offset = preview.lastOffset;
    const auto& anchor = preview.lastMesh;
    const float lengthSq = offset.x*offset.x + offset.y*offset.y + offset.z*offset.z;
    if (lengthSq < 1e-8f)
        return {};
    const float remaining = ((anchor.x - mesh[0])*offset.x + (anchor.y - mesh[1])*offset.y +
                             (anchor.z - mesh[2])*offset.z) / lengthSq;
    const float fade = fmaxf(0, 1 - (float)elapsed / blendTime);
    const float scale = fminf(fade, fmaxf(0, remaining));
    return {scale * offset.x, scale * offset.y, scale * offset.z};
}

float pickupOffset(float y, float fraction)
{
    const float from = preview.offsets[0].y;
    const float to = preview.offsets[1].y;
    const float lift = from + (to - from) * fraction;
    return fminf(lift, fmaxf(0, preview.pickupY + lift - y));
}

bool offsetBlocked(void* scene, const NLCollisionPackage* package, NLEntity* avatar, ULONGLONG now)
{
    // Test the extra displacement at both ends of native interpolation.
    for (unsigned end = 0; end < 2; end++) {
        NLTransform mesh, body;
        ((MeshPose)(physicsImage + 0x086A90))(package, &mesh, (float)end);
        const NLVec3 offset = preview.blending ? blendOffset(mesh.position, now - preview.blending) :
                              NLVec3{0, pickupOffset(mesh.position[1], (float)end), 0};
        if (offset.x == 0 && offset.y == 0 && offset.z == 0)
            continue;
        ((NLTransform* (*)(const NLCollisionPackage*, NLTransform*, int, float))(physicsImage + 0x087B00))(
            package, &body, 0, (float)end);
        const NLVec3 from{body.position[0], body.position[1], body.position[2]};
        const NLVec3 to{from.x + offset.x, from.y + offset.y, from.z + offset.z};
        if (!propPreviewBounds(package, body.rotation, preview.bounds, preview.centerOffset) ||
            previewBlocked(scene, package, avatar, from, to))
            return true;
    }
    return false;
}

bool advanceBlend(void* scene, const NLCollisionPackage* package, NLEntity* avatar, ULONGLONG now)
{
    if (!preview.blending)
        return false;
    if (now - preview.blending >= blendTime)
        clearPreview(nullptr);
    else if (offsetBlocked(scene, package, avatar, now))
        clearPreview("blend-blocked");
    return true;
}

bool newPickupHold()
{
    return later(clientHold.serial, preview.priorHold) &&
           (preview.hold.serial || later(clientHold.tick, preview.hold.tick));
}

ULONGLONG previewDeadline()
{
    return preview.started + (preview.pickup && preview.hold.serial ? pickupPlayoutTime : previewTime);
}

void advancePickup(void* scene, const NLCollisionPackage* package, NLEntity* avatar, ULONGLONG now)
{
    const auto* root = entityTransform(avatar);
    if (!root || (preview.steps && root->teleportSequence != preview.pickupTeleport)) {
        clearPreview("pickup-invalidated");
        return;
    }
    if (advanceBlend(scene, package, avatar, now))
        return;

    const bool latePlayout = preview.hold.serial && !later(preview.hold.tick, viewTick) &&
                             viewTick - preview.hold.tick >= pickupPlayoutTicks;
    const char* ended = now >= previewDeadline() || latePlayout ? "pickup-timeout" : nullptr;
    if (!ended && newPickupHold()) {
        if (clientHold.phase != launchHeld || !sameBody(preview.hold, clientHold) ||
            (preview.hold.serial && preview.hold.serial != clientHold.serial)) {
            ended = "pickup-rejected";
        } else if (!preview.hold.serial) {
            preview.hold = clientHold;
            // Confirmation may arrive before the first held pose is played.
            preview.started = now;
            traceLaunch("pickup-confirmed", preview.hold, viewTick, preview.input);
        }
    }
    if (!ended && (!launchDown || preview.pickupCancelled))
        ended = "pickup-input-ended";
    if (ended) {
        traceLaunch(ended, preview.hold, viewTick, preview.input);
        preview.blending = min(previewDeadline(), now);
        if (!preview.drawn || offsetBlocked(scene, package, avatar, now))
            clearPreview(nullptr);
        return;
    }

    auto meshPose = (MeshPose)(physicsImage + 0x086A90);
    NLTransform mesh;
    if (!preview.steps) {
        meshPose(package, &mesh, 1);
        preview.pickupY = mesh.position[1];
        preview.pickupTeleport = root->teleportSequence;
    }
    preview.offsets[0] = preview.offsets[1];
    if (preview.steps < _countof(pickupLift))
        preview.offsets[1].y = pickupLift[preview.steps++];
    if (preview.hold.serial && !later(preview.hold.tick, viewTick)) {
        meshPose(package, &mesh, 0);
        if (mesh.position[1] >= preview.pickupY + preview.offsets[1].y - 0.001f) {
            clearPreview("pickup-handoff");
            return;
        }
    }
    if (offsetBlocked(scene, package, avatar, now))
        clearPreview("pickup-blocked");
}

void advanceLaunch(void* scene, NLDynamicCollision* collision)
{
    const LaunchNotice& hold = preview.hold;
    NLEntity* avatar = followedAvatar == (clientOwner | playerLayer::guestJesse) ? entityForID(followedAvatar) : nullptr;
    auto* health = avatar ? (const NLGameHealth*)componentWithTable(avatar, image + 0xD53110) : nullptr;
    const auto* package = livePackage(collision);
    if (!avatar || (health && health->dead) || !sameBody(hold, launchBody(package))) {
        clearPreview("invalidated");
        return;
    }
    const ULONGLONG now = GetTickCount64();
    if (preview.pickup) {
        advancePickup(scene, package, avatar, now);
        return;
    }
    if (clientHold.phase == launchHeld && later(clientHold.serial, hold.serial)) {
        clearPreview("hold-replaced");
        return;
    }
    const LaunchNotice& result = clientResults[hold.serial % launchResults];
    if (result.serial == hold.serial && (result.phase == launchCancelled || !sameBody(hold, result))) {
        clearPreview("rejected");
        return;
    }

    if (advanceBlend(scene, package, avatar, now))
        return;
    if (now - preview.started >= previewTime) {
        clearPreview("timeout");
        return;
    }
    NLTransform body;
    ((NLTransform* (*)(const NLCollisionPackage*, NLTransform*, int, float))(physicsImage + 0x087B00))(
        package, &body, 0, 1.0f);
    const NLVec3 first{body.position[0], body.position[1], body.position[2]};
    if (!validPosition(body.position) || !validRotation(body.rotation) ||
        !propPreviewBounds(package, body.rotation, preview.bounds, preview.centerOffset)) {
        clearPreview("unsupported-bounds");
        return;
    }
    const unsigned index = clientIndex.findOrAdd(hold.id, hold.chunk, false);
    if (result.serial == hold.serial && result.phase == launchReleased && index != bodyLimit) {
        const ClientBody& state = clientBodies[index];
        for (unsigned i = 1; i <= state.count; i++) {
            const auto& sample = state.history[(state.next + historySize - i) % historySize];
            if (later(sample.tick, viewTick))
                continue;
            if (sameBody(hold, sample) && !later(result.tick, sample.tick)) {
                unsigned step = sample.tick - result.tick + 1;
                if (step < preview.steps)
                    break;
                if (step > preview.steps) {
                    clearPreview("authority-ahead");
                    return;
                }
                // Compare the release displacement at the same age, without
                // counting the preview's input-to-host delay as flight.
                const PropMotionSample* before = nullptr;
                for (unsigned j = i + 1; j <= state.count; j++) {
                    const auto& prior = state.history[(state.next + historySize - j) % historySize];
                    if (prior.tick == result.tick - 1 && sameBody(hold, prior))
                        before = &prior;
                }
                const auto& offset = preview.offsets[step];
                float error = 0;
                if (before) {
                    const auto& start = preview.offsets[0];
                    const float matched[] = {before->pose.position[0] + offset.x - start.x,
                                             before->pose.position[1] + offset.y - start.y,
                                             before->pose.position[2] + offset.z - start.z};
                    error = sqrtf(distanceSquared(matched, sample.pose.position));
                }
                traceLaunch(before ? "handoff" : "handoff-no-reference", result, sample.tick, preview.input, error);
                if (preview.drawn && error < 0.5f) {
                    preview.blending = now;
                    if (offsetBlocked(scene, package, avatar, now))
                        clearPreview("blend-blocked");
                } else {
                    clearPreview(nullptr);
                }
                return;
            }
            break;
        }
    }

    if (preview.steps == previewSteps)
        preview.stopped = true;
    if (!preview.steps && !seedFlight(scene, package, avatar, body.position)) {
        clearPreview("no-clear-seed");
        return;
    }
    // Measured at 30 Hz: the first two native post-step speeds are about
    // 1.15 and 7 units/s. Leave the steep part of the ramp to authority.
    constexpr float speed[] = {1.15f, 7.0f};
    constexpr float dt = 1.0f / 30.0f;
    NLVec3 offset = preview.offsets[preview.steps];
    if (!preview.stopped) {
        const float ramp = dt * speed[preview.steps];
        const float gravity = dt * dt * (0.5f + preview.steps);
        offset.x += ramp * preview.direction[0] + gravity * preview.gravity[0];
        offset.y += ramp * preview.direction[1] + gravity * preview.gravity[1];
        offset.z += ramp * preview.direction[2] + gravity * preview.gravity[2];
    }
    const NLVec3 next{first.x + offset.x, first.y + offset.y, first.z + offset.z};
    if (previewBlocked(scene, package, avatar, first, next)) {
        clearPreview("blocked");
        return;
    }
    if (!preview.stopped)
        preview.offsets[++preview.steps] = offset;
}

void renderMelee(const NLCollisionPackage* package, NLTransform& mesh, uint64_t id)
{
    ULONGLONG started = meleeStarted.load(std::memory_order_relaxed);
    if (!started || GetTickCount64() - started >= meleeEnd)
        return;
    AcquireSRWLockShared(&clientLock);
    started = meleeStarted.load(std::memory_order_relaxed);
    const ULONGLONG age = GetTickCount64() - started;
    if (started && age < meleeEnd) {
        for (unsigned i = 0; i < meleeCount; i++) {
            const auto& prop = meleePreview[i];
            if (id != (prop.body.id | clientOwner) || !sameBody(prop.body, launchBody(package)))
                continue;
            const float lead = prop.reach * (age < meleeHold ? fminf(1, (float)age / meleeRise) :
                              (float)(meleeEnd - age) / (meleeEnd - meleeHold));
            const auto& dir = prop.direction;
            const float moved = (mesh.position[0] - prop.origin.x)*dir.x +
                                (mesh.position[1] - prop.origin.y)*dir.y +
                                (mesh.position[2] - prop.origin.z)*dir.z;
            const float offset = fmaxf(0, lead - fmaxf(0, moved));
            mesh.position[0] += offset * dir.x;
            mesh.position[1] += offset * dir.y;
            mesh.position[2] += offset * dir.z;
            static thread_local ULONGLONG reported;
            if (launchTrace && offset > 0 && reported != started) {
                reported = started;
                char message[112];
                sprintf_s(message, "Melee mesh preview: %016llx, offset %.3f at %llu ms", id, offset, age);
                logMessage(message);
            }
            break;
        }
    }
    ReleaseSRWLockShared(&clientLock);
}

NLTransform* renderPredictedProp(const NLCollisionPackage* package, NLTransform* mesh, float fraction)
{
    auto native = (MeshPose)(physicsImage + 0x086A90);
    NLTransform* result = native(package, mesh, fraction);
    if (_ReturnAddress() != coreImage + meshPoseReturn || !package->owner || !package->owner->state)
        return result;
    const uint64_t id = package->owner->state->globalID;
    renderShieldRock(id, *result, fraction);
    if (followedAvatar != (clientOwner | playerLayer::guestJesse))
        return result;
    if (id != previewRenderBody.load(std::memory_order_relaxed)) {
        renderMelee(package, *result, id);
        return result;
    }
    AcquireSRWLockExclusive(&clientLock);
    if (preview.hold.id && id == (clientOwner | preview.hold.id) && sameBody(preview.hold, launchBody(package))) {
        const ULONGLONG now = GetTickCount64(), deadline = previewDeadline();
        NLVec3 offset{};
        if (preview.blending) {
            offset = blendOffset(result->position, now - preview.blending);
        } else if (preview.pickup && now >= deadline) {
            offset = blendOffset(result->position, now - deadline);
        } else if (preview.steps && now < deadline) {
            const float alpha = preview.stopped ? 1.0f : fminf(1, fmaxf(0, fraction));
            if (preview.pickup) {
                offset.y = pickupOffset(result->position[1], alpha);
            } else {
                const NLVec3& first = preview.offsets[preview.steps - 1];
                const NLVec3& next = preview.offsets[preview.steps];
                offset = {first.x + alpha * (next.x - first.x), first.y + alpha * (next.y - first.y),
                          first.z + alpha * (next.z - first.z)};
            }
            preview.lastOffset = offset;
            preview.lastMesh = {result->position[0] + offset.x, result->position[1] + offset.y,
                                result->position[2] + offset.z};
            if (!preview.drawn && (offset.x != 0 || offset.y != 0 || offset.z != 0)) {
                traceLaunch(preview.pickup ? "pickup-visible" : "visible", preview.hold, viewTick, preview.input);
                preview.drawn = true;
            }
        }
        result->position[0] += offset.x;
        result->position[1] += offset.y;
        result->position[2] += offset.z;
    }
    ReleaseSRWLockExclusive(&clientLock);
    return result;
}

void resetLaunchView()
{
    clientHold = {};
    clientPickup = {};
    memset(clientResults, 0, sizeof(clientResults));
    clientHoldTick = pickupHintTick = lastInput = usedHold = 0;
    holdReceived = pickupHintReceived = 0;
    sawInput = launchDown = false;
    preview = {};
    previewRenderBody = 0;
    meleeCount = 0;
    meleeStarted = 0;
}

}

void beginServerPropMotion(uint32_t level)
{
    AcquireSRWLockExclusive(&serverLock);
    registeredProps.clear();
    serverIndex.clear();
    memset(serverBodies, 0, sizeof(serverBodies));
    memset(layouts, 0, sizeof(layouts));
    memset(propTopologies, 0, sizeof(propTopologies));
    serverTopologyCount = 0;
    memset(pages, 0, sizeof(pages));
    serverLevel = level;
    captured = false;
    serverHold = {};
    serverPickup = {};
    memset(serverResults, 0, sizeof(serverResults));
    releaseWritten = false;
    ReleaseSRWLockExclusive(&serverLock);
}

void beginClientPropMotion()
{
    AcquireSRWLockExclusive(&clientLock);
    if (clientLevel)
        priorClientLevel = clientLevel;
    clientLevel = 0;
    clientIndex.clear();
    clientTopologyCount = 0;
    receiving = true;
    playing = false;
    resetLaunchView();
    ReleaseSRWLockExclusive(&clientLock);
}

void clearPropMotion()
{
    beginServerPropMotion(0);
    AcquireSRWLockExclusive(&clientLock);
    clientIndex.clear();
    clientTopologyCount = 0;
    clientLevel = priorClientLevel = 0;
    receiving = playing = false;
    resetLaunchView();
    ReleaseSRWLockExclusive(&clientLock);
}

void trackServerProp(uint64_t id)
{
    AcquireSRWLockExclusive(&serverLock);
    if (serverLevel)
        registeredProps.findOrAdd(id, 0);
    ReleaseSRWLockExclusive(&serverLock);
}

void capturePropMotion()
{
    AcquireSRWLockExclusive(&serverLock);
    if (serverLevel) {
        const Byte* time = at<const Byte**>(clientTimeSlot)[1];
        serverTick = *(const uint32_t*)(time + 48);
        captureLaunch();
        const NLTransformComponent* players[playerLimit]{};
        for (int slot = 0; slot < playerLimit; slot++)
            if (NLEntity* avatar = avatarForSlot(serverOwner, slot))
                players[slot] = entityTransform(avatar);
        for (unsigned i = 0; i < registeredProps.count; i++) {
            NLEntity* entity = entityForID(registeredProps.keys[i].id | serverOwner);
            NLCollisionPackage* package = livePackage(propCollision(entity));
            if (!package || package->bodies.count > UINT16_MAX || package->owner->state != entity)
                continue;
            if (package->bodyChunkOffsets.count != package->bodies.count)
                continue;
            uint32_t layout = topologyHash(package);
            if (layout != layouts[i]) {
                captureTopology(i, entity, package, layout);
                layouts[i] = layout;
            }
            for (unsigned body = 0; body < package->bodies.count; body++)
                captureBody(i, entity, package, body, players);
        }
        captured = true;
    }
    ReleaseSRWLockExclusive(&serverLock);
}

uint32_t writePropMotion(unsigned peer, Byte* data, size_t capacity)
{
    if (capacity < sizeof(PropMotionHeader))
        return 0;
    AcquireSRWLockExclusive(&serverLock);
    uint32_t size = 0;
    if (captured) {
        PropMotionHeader header{serverLevel, serverTick, 0, 0, 0};
        Byte* output = data + sizeof(header);
        capacity -= sizeof(header);
        LaunchNotice notices[launchResults + 1];
        unsigned noticeCount = 0;
        const LaunchNotice* recentRelease = nullptr;
        const bool sendHold = serverHold.phase == launchHeld || serverTick - holdClearTick < launchResultTicks;
        if (peer == 1 && serverHold.serial && sendHold && capacity >= sizeof(LaunchNotice) + sizeof(PropMotionSample)) {
            notices[noticeCount++] = serverHold;
            capacity -= sizeof(LaunchNotice);
            for (unsigned i = 0; i < launchResults && capacity >= sizeof(LaunchNotice) + sizeof(PropMotionSample); i++) {
                const auto& result = serverResults[(holdSerial - i) % launchResults];
                if (!result.serial || serverTick - result.tick >= launchResultTicks)
                    continue;
                notices[noticeCount++] = result;
                capacity -= sizeof(LaunchNotice);
                if (!recentRelease && result.phase == launchReleased && serverTick - result.tick < historySize)
                    recentRelease = &result;
            }
        }
        if (peer == 1 && serverPickup.body.id && capacity >= sizeof(LaunchPickupHint) + sizeof(PropMotionSample)) {
            header.pickupSize = sizeof(LaunchPickupHint);
            capacity -= header.pickupSize;
        }
        const LaunchNotice* priorityPose = recentRelease;
        if (!priorityPose && noticeCount && serverHold.phase == launchHeld && serverTick - serverHold.tick < historySize)
            priorityPose = &serverHold;
        PropPages& page = pages[peer];
        const size_t topologyRoom = priorityPose ? capacity - sizeof(PropMotionSample) : capacity;
        header.topologySize = (uint16_t)writeTopology(output, topologyRoom, page.recentTopology, true);
        if (!header.topologySize && serverTick - page.lastOldTopology >= historySize) {
            header.topologySize = (uint16_t)writeTopology(output, topologyRoom, page.oldTopology, false);
            if (header.topologySize)
                page.lastOldTopology = serverTick;
        }
        output += header.topologySize;
        capacity -= header.topologySize;
        unsigned budget = (unsigned)min(capacity / sizeof(PropMotionSample), propMotionPage);
        unsigned count = 0;
        if (priorityPose && budget) {
            unsigned index = serverIndex.findOrAdd(priorityPose->id, priorityPose->chunk, false);
            if (index != bodyLimit) {
                const auto& state = serverBodies[index];
                if (state.seen == serverTick && sameBody(*priorityPose, state.sample) &&
                    !later(priorityPose->tick, state.sample.tick)) {
                    memcpy(output, &state.sample, sizeof(state.sample));
                    count++;
                }
            }
        }
        unsigned reserve = min(budget / 4, 4u);
        count += writePage(output + count * sizeof(PropMotionSample), budget - reserve - count, page.fast, fast);
        unsigned remaining = budget - count;
        count += writePage(output + count * sizeof(PropMotionSample), remaining - (remaining >= 3 ? 1 : 0), page.moving, moving);
        count += writePage(output + count * sizeof(PropMotionSample), min(budget - count, 3u), page.settled, settled);
        count += writePage(output + count * sizeof(PropMotionSample), min(budget - count, 1u), page.baseline, baseline);
        header.poseCount = (uint16_t)count;
        size = (uint32_t)(sizeof(header) + header.topologySize + count * sizeof(PropMotionSample));
        if (header.pickupSize) {
            memcpy(data + size, &serverPickup, sizeof(serverPickup));
            size += header.pickupSize;
        }
        if (noticeCount) {
            memcpy(data + size, notices, noticeCount * sizeof(LaunchNotice));
            size += noticeCount * sizeof(LaunchNotice);
        }
        memcpy(data, &header, sizeof(header));
    }
    ReleaseSRWLockExclusive(&serverLock);
    return size;
}

void readPropMotion(const Byte* data, uint32_t size)
{
    if (size < sizeof(PropMotionHeader))
        return;
    PropMotionHeader header;
    memcpy(&header, data, sizeof(header));
    if (header.pickupSize && header.pickupSize != sizeof(LaunchPickupHint))
        return;
    size_t poseEnd = sizeof(header) + header.topologySize + header.poseCount * sizeof(PropMotionSample);
    size_t bodySize = poseEnd + header.pickupSize;
    if (!header.level || header.poseCount > propMotionPage || size < bodySize ||
        (size - bodySize) % sizeof(LaunchNotice) || (size - bodySize) / sizeof(LaunchNotice) > launchResults + 1)
        return;

    AcquireSRWLockExclusive(&clientLock);
    if (receiving && !clientLevel && later(header.level, priorClientLevel)) {
        clientLevel = header.level;
        receivedTick = header.tick;
    }
    if (receiving && header.level == clientLevel) {
        if (later(header.tick, receivedTick))
            receivedTick = header.tick;
        if (header.topologySize)
            readTopology(data + sizeof(header), header.topologySize, header.tick);
        if (!hosting && header.tick == receivedTick && (pickupHintTick != header.tick || !pickupHintReceived)) {
            clientPickup = {};
            pickupHintTick = header.tick;
            pickupHintReceived = GetTickCount64();
            if (header.pickupSize) {
                LaunchPickupHint hint;
                memcpy(&hint, data + poseEnd, sizeof(hint));
                if (propOrActorID(hint.body.id) && hint.body.chunk != UINT16_MAX && hint.body.tick == header.tick &&
                    validPosition(hint.cameraPosition) && validRotation(hint.cameraRotation))
                    clientPickup = hint;
            }
        }
        if (!hosting && bodySize < size) {
            for (size_t offset = bodySize; offset < size; offset += sizeof(LaunchNotice)) {
                LaunchNotice notice;
                memcpy(&notice, data + offset, sizeof(notice));
                if (!notice.serial || !propOrActorID(notice.id) || notice.chunk == UINT16_MAX ||
                    later(notice.tick, header.tick))
                    continue;
                if (offset == bodySize && notice.phase <= launchHeld &&
                    (!clientHold.serial || later(header.tick, clientHoldTick))) {
                    if (notice.phase == launchHeld && notice.serial != clientHold.serial)
                        traceLaunch("confirmed", notice, header.tick);
                    clientHold = notice;
                    clientHoldTick = header.tick;
                    holdReceived = GetTickCount64();
                } else if (offset != bodySize && (notice.phase == launchReleased || notice.phase == launchCancelled)) {
                    auto& result = clientResults[notice.serial % launchResults];
                    if (!result.serial || later(notice.serial, result.serial)) {
                        result = notice;
                        if (!preview.pickup && notice.serial == preview.hold.serial)
                            traceLaunch("result-received", notice, notice.tick, preview.input);
                    }
                }
            }
        }
        const Byte* poses = data + sizeof(header) + header.topologySize;
        for (unsigned i = 0; i < header.poseCount; i++) {
            PropMotionSample sample;
            memcpy(&sample, poses + i * sizeof(sample), sizeof(sample));
            if (!propOrActorID(sample.id) || !sample.bodyCount || sample.chunk == UINT16_MAX ||
                later(sample.tick, header.tick) || sample.layer >= 32 ||
                !validPosition(sample.pose.position) || !validRotation(sample.pose.rotation))
                continue;
            if (!preview.pickup && preview.hold.serial && !preview.receivedPose && sameBody(preview.hold, sample)) {
                const auto& result = clientResults[preview.hold.serial % launchResults];
                if (result.serial == preview.hold.serial && result.phase == launchReleased &&
                    !later(result.tick, sample.tick)) {
                    preview.receivedPose = true;
                    traceLaunch("release-pose-received", result, sample.tick, preview.input);
                }
            }
            unsigned existing = clientIndex.count;
            unsigned index = clientIndex.findOrAdd(sample.id, sample.chunk);
            if (index == bodyLimit)
                continue;
            ClientBody& state = clientBodies[index];
            // The first sample for a slot after travel can reuse its storage.
            if (index == existing) {
                state.count = state.next = 0;
                state.topology = nullptr;
                for (unsigned j = 0; j < clientTopologyCount; j++) {
                    if (clientTopologies[j].header.id == sample.id) {
                        state.topology = &clientTopologies[j].header;
                        break;
                    }
                }
            }
            if (state.count && !later(sample.tick, state.history[(state.next + historySize - 1) % historySize].tick))
                continue;
            state.history[state.next] = sample;
            state.next = (state.next + 1) % historySize;
            state.count = min(state.count + 1, historySize);
        }
    }
    ReleaseSRWLockExclusive(&clientLock);
}

void applyPropMotion(void* scene)
{
    AcquireSRWLockExclusive(&clientLock);
    if (clientLevel) {
        uint32_t target = receivedTick - playoutDelay;
        if (!playing || (int32_t)(target - viewTick) > (int32_t)maxMotionGap)
            viewTick = target;
        else if (later(target, viewTick))
            viewTick++;
        playing = true;
        for (unsigned i = 0; i < clientTopologyCount; i++)
            applyTopology(clientTopologies[i]);
        for (unsigned i = 0; i < clientIndex.count; i++)
            playBody(clientBodies[i]);
        if (meleeCount) {
            for (unsigned i = 0; i < meleeCount; i++)
                if (auto* collision = propCollision(entityForID(meleePreview[i].body.id | clientOwner)))
                    callCoreMethod(0x11E790, collision);
            if (GetTickCount64() - meleeStarted.load(std::memory_order_relaxed) >= meleeEnd) {
                meleeStarted = 0;
                meleeCount = 0;
            }
        }
        if (preview.hold.id) {
            auto* collision = propCollision(entityForID(preview.hold.id | clientOwner));
            advanceLaunch(scene, collision);
            // A held prop can stop receiving variable updates when its
            // authority pose is stationary. Also schedule the final restore.
            if (collision)
                callCoreMethod(0x11E790, collision);
        }
    }
    ReleaseSRWLockExclusive(&clientLock);
}

void sampleLaunchInput(const NLCharacterInputFrame& input)
{
    if (hosting || !launchPrediction)
        return;
    AcquireSRWLockExclusive(&clientLock);
    if (!sawInput || later(input.inputIndex, lastInput)) {
        const ULONGLONG now = GetTickCount64();
        const bool aimed = clientLevel && followedAvatar == (clientOwner | playerLayer::guestJesse) &&
                           validRotation(input.cameraRotation) && validPosition(input.cameraPosition);
        const bool pressed = !launchDown && input.ability2 && !input.dropLaunch && !input.secondaryLaunch;
        const bool released = launchDown && !input.ability2 && !input.dropLaunch && !input.secondaryLaunch;
        if (preview.pickup && (input.dropLaunch || input.secondaryLaunch))
            preview.pickupCancelled = true;
        if (pressed) {
            if (aimed && !preview.hold.id && clientPickup.body.id && now - pickupHintReceived < 200 &&
                clientHold.phase != launchHeld && predictions::launchPickupAllowed() &&
                fabsf(rotationDot(input.cameraRotation, clientPickup.cameraRotation)) > 0.995f &&
                distanceSquared(input.cameraPosition, clientPickup.cameraPosition) < 1.0f) {
                preview = {};
                preview.pickup = true;
                preview.hold = clientPickup.body;
                preview.priorHold = clientHold.serial;
                preview.input = input.inputIndex;
                preview.started = now;
                previewRenderBody = clientOwner | preview.hold.id;
                traceLaunch("pickup-input", preview.hold, viewTick, preview.input);
            } else {
                traceLaunch("pickup-unpredicted", clientPickup.body, viewTick, input.inputIndex);
            }
        }
        const bool matchingPickup = preview.pickup && newPickupHold() && sameBody(preview.hold, clientHold) &&
                                    (!preview.hold.serial || preview.hold.serial == clientHold.serial);
        if (released && aimed && (!preview.hold.id || matchingPickup) && clientHold.phase == launchHeld &&
            now - holdReceived < 250 && (!usedHold || later(clientHold.serial, usedHold))) {
            usedHold = clientHold.serial;
            const NLVec3 carry = matchingPickup && !preview.blending && now < previewDeadline() ?
                                 preview.lastOffset : NLVec3{};
            preview = {};
            preview.hold = clientHold;
            preview.offsets[0] = carry;
            preview.input = input.inputIndex;
            preview.started = now;
            previewRenderBody = clientOwner | preview.hold.id;
            memcpy(preview.camera, input.cameraRotation, sizeof(preview.camera));
            memcpy(preview.eye, input.cameraPosition, sizeof(preview.eye));
            traceLaunch("input-release", preview.hold, viewTick, preview.input);
        } else if (released) {
            traceLaunch("release-unpredicted", clientHold, viewTick, input.inputIndex);
        }
        sawInput = true;
        launchDown = input.ability2;
        lastInput = input.inputIndex;
    }
    ReleaseSRWLockExclusive(&clientLock);
}

void cancelLaunchPrediction()
{
    if (!launchPrediction)
        return;
    AcquireSRWLockExclusive(&clientLock);
    if (preview.hold.id) {
        if (auto* collision = propCollision(entityForID(preview.hold.id | clientOwner)))
            callCoreMethod(0x11E790, collision);
        clearPreview("avatar-inactive");
    }
    clientPickup = {};
    if (clientHold.serial)
        usedHold = clientHold.serial;
    ReleaseSRWLockExclusive(&clientLock);
}

void previewMeleeImpulse(const Byte* request)
{
    if (followedAvatar != (clientOwner | playerLayer::guestJesse) ||
        *(MeshPose*)(coreImage + meshPoseSlot) != &renderPredictedProp)
        return;
    NLEntity* avatar = entityForID(followedAvatar);
    if (!avatar || avatar->instanceHandle != *(const uint32_t*)(request + 4))
        return;
    void* scene = at<void* (*)()>(0xCDD218)();
    const auto& center = *(const NLVec3*)(request + 68);
    const float radius = *(const float*)(request + 88);
    if (!scene || !validPosition((const float*)(request + 68)) ||
        !(*(const float*)(request + 84) >= 0 && radius > 0 && radius < 10))
        return;
    // Same read-only scene overlap and mask the native blast uses to find bodies.
    using Find = size_t (*)(void*, const NLVec3*, float, uint32_t*, size_t, int);
    uint32_t handles[64];
    const size_t count = ((Find)(physicsImage + 0x055BD0))(scene, &center, radius, handles, _countof(handles), 0x23);
    using Lookup = NLEntity* (*)(void*, uint32_t);
    using Rigid = const NLRigidBody* (*)(NLEntity*);
    AcquireSRWLockExclusive(&clientLock);
    for (unsigned i = 0; i < meleeCount; i++)
        if (auto* collision = propCollision(entityForID(meleePreview[i].body.id | clientOwner)))
            callCoreMethod(0x11E790, collision);
    meleeCount = 0;
    for (size_t i = 0; i < min(count, _countof(handles)) && meleeCount < _countof(meleePreview); i++) {
        NLEntity* hit = at<Lookup>(0xCE0CA0)(at<void**>(0xCE0CB8)[0], handles[i]);
        const auto* rigid = ((Rigid)(image + 0x097030))(hit);
        const auto* package = rigid ? rigid->package : nullptr;
        const LaunchNotice body = launchBody(package);
        if (!body.id || body.id == preview.hold.id || !dynamicActor(package, 0) || bodyLayer(package, 0) == 4)
            continue;
        NLTransform mesh;
        ((MeshPose)(physicsImage + 0x086A90))(package, &mesh, 1.f);
        NLVec3 origin{mesh.position[0], mesh.position[1], mesh.position[2]};
        NLVec3 dir{origin.x - center.x, fmaxf(.25f, origin.y - center.y), origin.z - center.z};
        const float distance = sqrtf(dir.x*dir.x + dir.y*dir.y + dir.z*dir.z);
        if (distance >= radius)
            continue;
        dir = {dir.x / distance, dir.y / distance, dir.z / distance};
        LaunchShape bounds;
        NLVec3 shapeCenter;
        if (!propPreviewBounds(package, mesh.rotation, bounds, shapeCenter))
            continue;
        const float reach = .16f * (1.f - distance / radius);
        const NLVec3 from{origin.x + shapeCenter.x, origin.y + shapeCenter.y, origin.z + shapeCenter.z};
        const NLVec3 to{from.x + reach*dir.x, from.y + reach*dir.y, from.z + reach*dir.z};
        NLPhysicsQueryHit hitResult{};
        if (!launchSweep(scene, package, avatar, bounds, from, to, hitResult, true))
            meleePreview[meleeCount++] = {body, origin, dir, reach};
    }
    meleeStarted = meleeCount ? GetTickCount64() : 0;
    if (launchTrace) {
        char message[160];
        sprintf_s(message, "Melee preview: %.2f %.2f %.2f radius %.2f, %zu query hits, %u mesh previews",
                  center.x, center.y, center.z, radius, count, meleeCount);
        logMessage(message);
    }
    ReleaseSRWLockExclusive(&clientLock);
}

bool installLaunchPrediction()
{
    launchTrace = GetEnvironmentVariableW(L"CSRM_PROP_TRACE", nullptr, 0) != 0;
    auto* mesh = (MeshPose*)(coreImage + meshPoseSlot);
    if (*mesh != (MeshPose)(physicsImage + 0x086A90))
        return false;
    WritableRegion meshSlot(meshPoseSlot, sizeof(*mesh), coreImage);
    if (!meshSlot.writable)
        return false;
    *mesh = &renderPredictedProp;
    if (hosting) {
        auto* slot = (SetVelocity*)(image + linearVelocitySlot);
        if (*slot != (SetVelocity)(physicsImage + 0x088FC0))
            return false;
        WritableRegion velocity(linearVelocitySlot, sizeof(*slot));
        if (!velocity.writable)
            return false;
        originalSetVelocity = *slot;
        *slot = &releaseVelocity;
    } else {
        launchPrediction = inputReplayAvailable &&
            !GetEnvironmentVariableW(L"CSRM_NO_LAUNCH_PREDICTION", nullptr, 0);
    }
    return true;
}

}
