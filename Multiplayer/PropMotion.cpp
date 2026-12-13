#include "MultiplayerInternal.h"
#include "PropMotion.h"
#include <math.h>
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

    unsigned findOrAdd(uint64_t id, uint16_t chunk)
    {
        unsigned slot = (unsigned)((id >> 14) + 31u * chunk) & (hashSize - 1);
        while (slots[slot]) {
            unsigned index = slots[slot] - 1;
            if (keys[index].id == id && keys[index].chunk == chunk)
                return index;
            slot = (slot + 1) & (hashSize - 1);
        }
        if (count == bodyLimit)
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
        PropMotionHeader header{serverLevel, serverTick, 0, 0};
        Byte* output = data + sizeof(header);
        capacity -= sizeof(header);
        PropPages& page = pages[peer];
        header.topologySize = (uint16_t)writeTopology(output, capacity, page.recentTopology, true);
        if (!header.topologySize && serverTick - page.lastOldTopology >= historySize) {
            header.topologySize = (uint16_t)writeTopology(output, capacity, page.oldTopology, false);
            if (header.topologySize)
                page.lastOldTopology = serverTick;
        }
        output += header.topologySize;
        capacity -= header.topologySize;
        unsigned budget = (unsigned)min(capacity / sizeof(PropMotionSample), propMotionPage);
        unsigned reserve = min(budget / 4, 4u);
        unsigned count = writePage(output, budget - reserve, page.fast, fast);
        unsigned remaining = budget - count;
        count += writePage(output + count * sizeof(PropMotionSample), remaining - (remaining >= 3 ? 1 : 0), page.moving, moving);
        count += writePage(output + count * sizeof(PropMotionSample), min(budget - count, 3u), page.settled, settled);
        count += writePage(output + count * sizeof(PropMotionSample), min(budget - count, 1u), page.baseline, baseline);
        header.poseCount = (uint16_t)count;
        memcpy(data, &header, sizeof(header));
        size = (uint32_t)(sizeof(header) + header.topologySize + count * sizeof(PropMotionSample));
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
    if (!header.level || header.poseCount > propMotionPage ||
        size != sizeof(header) + header.topologySize + header.poseCount * sizeof(PropMotionSample))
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
        const Byte* poses = data + sizeof(header) + header.topologySize;
        for (unsigned i = 0; i < header.poseCount; i++) {
            PropMotionSample sample;
            memcpy(&sample, poses + i * sizeof(sample), sizeof(sample));
            if (!propOrActorID(sample.id) || !sample.bodyCount || sample.chunk == UINT16_MAX ||
                later(sample.tick, header.tick) || sample.layer >= 32 ||
                !validPosition(sample.pose.position) || !validRotation(sample.pose.rotation))
                continue;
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

void applyPropMotion()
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
    }
    ReleaseSRWLockExclusive(&clientLock);
}

}
