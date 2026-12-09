#include "MultiplayerInternal.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace lan {

struct TrackedProp {
    uint64_t id;
    int body;
    uint32_t lastHeld;
};

TrackedProp trackedProps[propLimit];
uint64_t spawnedProps[propLimit];
struct BrokenProp {
    uint64_t id, archetype;
    uint16_t nextBone;
    BrokenProp* next;
};
BrokenProp* brokenProps;
BrokenProp* nextBrokenProp;
SRWLOCK breakLock = SRWLOCK_INIT;
float fracturePageTime;

void rememberBrokenProp(NLEntity* owner, bool justBroke)
{
    uint64_t id = owner->globalID | serverOwner;
    AcquireSRWLockExclusive(&breakLock);
    BrokenProp* prop = brokenProps;
    while (prop && prop->id != id)
        prop = prop->next;
    if (!prop) {
        prop = (BrokenProp*)malloc(sizeof(BrokenProp));
        if (prop) {
            *prop = {id, owner->archetypeID, 0, brokenProps};
            brokenProps = prop;
        }
    }
    if (prop && (justBroke || !nextBrokenProp))
        nextBrokenProp = prop;
    ReleaseSRWLockExclusive(&breakLock);
}

void renderProp(NLDynamicCollision* collision)
{
    // A transform change can create a package before its resource arrives.
    // The retail render update reads the resource's body table immediately.
    if (collision->package && !collision->package->resource)
        return;
    // On a standalone client, the retail fallback overwrites the bone pins
    // with an intact mesh whenever the prop moves. Retain the server's mesh.
    if (hosting || collision->package || collision->subMesh != 1)
        updateRenderOutputPins(collision);

    // Some placed props already use their fractured mesh when the layer loads;
    // no break event is sent for that starting state.
    if (hosting && collision->package && collision->subMesh == 1 &&
        !componentWithTable(collision->state->owner, image + 0xD22278))
        rememberBrokenProp(collision->state->owner, false);
}

void bindPropRenderPin()
{
    using NodeType = NLFlowNodeType* (*)();
    NLFlowNodeType* type = ((NodeType)(coreImage + 0x31B80))();
    int index = at<PinByName>(0xCDF7A8)(type, "m_updateVariableUpdate");
    if (index >= 0) {
        struct RenderPin {
            unsigned char reserved[112];
            decltype(updateRenderOutputPins) render;
        };
        RenderPin* pin = (RenderPin*)at<PinAt>(0xCDE478)(type, index);
        if (pin->render == updateRenderOutputPins)
            pin->render = &renderProp;
    }
}

static NLDynamicCollision* propCollision(NLEntity* prop)
{
    NLComponent* collision = componentWithTable(prop, coreImage + 0x5BD6E8);

    if (collision)
        return (NLDynamicCollision*)collision->instance;

    return nullptr;
}

void trackHeldProp(uint32_t propHandle, uint32_t rigidHandle)
{
    if (!propHandle || !rigidHandle)
        return;

    NLEntity* prop = serverEntity(propHandle);
    NLEntity* rigidEntity = serverEntity(rigidHandle);
    if (!prop || !rigidEntity)
        return;

    NLComponent* rigid = componentWithTable(rigidEntity, coreImage + 0x5960C0);
    if (!rigid || !rigid->instance)
        return;

    NLRigidBody* body = (NLRigidBody*)rigid->instance;
    NLDynamicCollision* collision = propCollision(prop);
    if (!body->package || !collision || body->package != collision->package)
        return;

    TrackedProp* oldest = trackedProps;
    for (TrackedProp& tracked : trackedProps) {
        if (tracked.id == prop->globalID && tracked.body == body->bodyIndex) {
            oldest = &tracked;
            break;
        }
        if (!tracked.id || (oldest->id && simulationFrame - tracked.lastHeld > simulationFrame - oldest->lastHeld))
            oldest = &tracked;
    }
    *oldest = {prop->globalID, body->bodyIndex, simulationFrame};
}

void rememberBreak(NLDynamicCollision* collision, NLVector* a, NLVector* b, NLVector* c)
{
    NLEntity* prop = collision->state->owner;
    if ((prop->globalID & serverOwner) == serverOwner && (a->count || b->count || c->count) &&
        !componentWithTable(prop, image + 0xD22278))
        rememberBrokenProp(prop, true);
    syncBreakEvents(collision, a, b, c);
}

void collectFracture(GameplayFrame& frame, float dt)
{
    // Dwell for several ticks so both clients can receive a page even when
    // world packets are coalesced. Revisit settled props and late-loaded layers.
    AcquireSRWLockShared(&breakLock);
    if (!nextBrokenProp) {
        ReleaseSRWLockShared(&breakLock);
        return;
    }
    BrokenProp prop = *nextBrokenProp;
    ReleaseSRWLockShared(&breakLock);

    Fracture& sample = frame.fracture;
    sample.id = prop.id & ~serverOwner;
    sample.archetype = prop.archetype;
    NLEntity* owner = entityForID(prop.id);
    NLDynamicCollision* collision = owner ? propCollision(owner) : nullptr;
    if (collision && collision->package && bodyCount(collision->package)) {
        updateRenderOutputPins(collision);
        sample.visible = collision->visible;
        sample.subMesh = (uint8_t)collision->subMesh;
        sample.world = collision->renderWorld;
        sample.total = (uint16_t)collision->currentBones.count;
        if (prop.nextBone < sample.total)
            sample.first = prop.nextBone;
        unsigned remaining = sample.total - sample.first;
        sample.count = (uint8_t)(remaining < bonesPerPage ? remaining : bonesPerPage);
        if (sample.count) {
            memcpy(frame.bones, (const BoneMatrix*)collision->currentBones.data + sample.first, sample.count * sizeof(BoneMatrix));
            const uint64_t* mask = (const uint64_t*)collision->visibleBones.data;
            if (sample.first / 64u < collision->visibleBones.count)
                sample.visibility = (uint32_t)(mask[sample.first / 64] >> (sample.first % 64));
        }
    }

    fracturePageTime += dt;
    if (fracturePageTime >= .1f) {
        fracturePageTime = 0;
        AcquireSRWLockExclusive(&breakLock);
        if (nextBrokenProp && nextBrokenProp->id == prop.id) {
            uint16_t end = sample.first + sample.count;
            nextBrokenProp->nextBone = end < sample.total ? end : 0;
            if (!nextBrokenProp->nextBone)
                nextBrokenProp = nextBrokenProp->next ? nextBrokenProp->next : brokenProps;
        }
        ReleaseSRWLockExclusive(&breakLock);
    }
}

void trackHeldProps(NLEntity* avatar)
{
    NLLaunchAbility* launch = (NLLaunchAbility*)componentWithTable(avatar, image + 0xCFE830);
    if (launch) {
        NLLaunchObject** objects = (NLLaunchObject**)launch->launchObjects.data;
        for (uint32_t i = 0; i < launch->launchObjects.count; i++)
            trackHeldProp(objects[i]->propHandle, objects[i]->rigidBodyHandle);
    }

    NLShieldAbility* shield = (NLShieldAbility*)componentWithTable(avatar, image + 0xCFA520);
    if (shield) {
        const NLShieldObject* objects = (const NLShieldObject*)shield->heldObjects.data;
        for (uint32_t i = 0; i < shield->heldObjects.count; i++)
            trackHeldProp(objects[i].propHandle, objects[i].rigidBodyHandle);
    }
}

bool loadedPropArchetype(uint64_t id)
{
    if ((id & (serverOwner | 0x3fff)) != 0x4D)
        return false;

    NLArchetype* archetype = (NLArchetype*)findObject(globalIDMap(), &id);

    if (!archetype)
        return false;

    // Packaged player_shield_objects archetypes also contain Shield scripts
    // and effects that are not part of the generic physical-prop allowlist.
    constexpr uint64_t shieldArchetypes[] = {
        0x10631F9F1FEA404D, 0x36FB28F86700804D, 0x344B966887B2C04D, 0x3136290DF6B0C04D,
        0x3A0C08CBC656004D, 0x295283C789AC404D, 0x2F97439E6D3BC04D, 0x0A95F9992CEE004D,
        0x093C2AA6D908C04D, 0x217FBA01F78B804D, 0x3C1AF79CA497C04D, 0x2F76C8663F65404D,
        0x2CF48433A56FC04D, 0x2734D4B95A77C04D, 0x073D95E209E6C04D, 0x3F31DBAB54E8004D,
        0x0A91EB34DA64004D, 0x3EC653ED3832C04D, 0x1934A452DDAD404D, 0x1A6A6E02AFA0804D,
        0x2B402C361444404D, 0x093899C01746C04D, 0x3DEB8391FBC7404D, 0x10D3EDBCD041004D,
        0x1B4EB7BE24D9004D
    };
    for (uint64_t shield : shieldArchetypes)
        if (id == shield)
            return true;

    bool mesh = false, collision = false;
    void*** components = (void***)archetype->components.data;

    for (uint32_t i = 0; i < archetype->components.count; i++) {
        void* table = *components[i];

        mesh |= table == image + 0xDB3268;
        collision |= table == physicsImage + 0x142338;

        // Only instantiate verified physical prop components. Placed objects
        // already loaded by the level do not need an archetype constructed.
        if (table != image + 0xDB11E0 && table != image + 0xDB3268 && table != physicsImage + 0x142338 &&
            table != physicsImage + 0x1421D8 && table != image + 0xDB14E8 && table != image + 0xDC4DE0 &&
            table != image + 0xDBC0E8 && table != image + 0xDC1C10 && table != image + 0xDB0A50)
            return false;
    }

    return mesh && collision;
}

void applyFracture(const GameplayFrame& frame)
{
    const Fracture& sample = frame.fracture;
    if (!propOrActorID(sample.id) || (sample.visible && (!validRotation(sample.world.rotation) || !validPosition(sample.world.position))))
        return;
    NLEntity* prop = entityForID(clientOwner | sample.id);
    if (!prop || prop->archetypeID != sample.archetype || prop->vtable != image + 0xD5C738)
        return;
    NLDynamicCollision* collision = propCollision(prop);
    if (!collision || collision->package || componentWithTable(prop, image + 0xD22278))
        return; // A host client already renders the shared server package.

    void* flow = **(void***)(coreImage + 0x58EC50);
    if (!flow)
        return;
    if (sample.visible) {
        NLPropMeshMapping** mapping = ((NLPropCollisionState*)collision->state)->mapping;
        if (!mapping || !*mapping)
            return;
        const NLPropBodyBones& bones = (*mapping)->subMeshes[sample.subMesh];
        unsigned count = 0;
        for (unsigned i = 0; i < bones.count; i++) {
            uint16_t bone = bones.indices[i];
            if (bone != UINT16_MAX && bone >= count)
                count = bone + 1;
        }
        if (sample.total != count)
            return;
        for (unsigned i = 0; i < sample.count; i++)
            for (float v : frame.bones[i].values)
                if (!(fabsf(v) < 100000))
                    return;

        collision->renderWorld = sample.world;
        callCoreMethod(0x29E60, flow, &collision->renderWorld);
    }

    // Downstream mesh pins reference these engine-owned vectors after this
    // network frame is released. Missing pages remain invisible until replay.
    unsigned words = (sample.total + 63u) / 64;
    if (collision->visibilityCount != sample.total) {
        callCoreMethod(0x2EB50, &collision->visibleBones, (size_t)words);
        collision->visibleBones.count = words;
        collision->visibilityCount = sample.total;
        if (words)
            memset(collision->visibleBones.data, 0, words * sizeof(uint64_t));
    }
    for (NLVector* bones : {&collision->currentBones, &collision->previousBones}) {
        if (bones->count != sample.total)
            callCoreMethod(0x121170, bones, (size_t)sample.total);
        if (sample.count)
            memcpy((BoneMatrix*)bones->data + sample.first, frame.bones, sample.count * sizeof(BoneMatrix));
    }
    if (sample.count) {
        uint64_t& word = ((uint64_t*)collision->visibleBones.data)[sample.first / 64];
        unsigned shift = sample.first % 64;
        word = (word & ~(0xFFFFFFFFULL << shift)) | ((uint64_t)sample.visibility << shift);
    }
    collision->visible = sample.visible != 0;
    collision->subMesh = sample.visible ? sample.subMesh : 1;
    callCoreMethod(0x29AC0, flow, &collision->visible);
    callCoreMethod(0x29AC0, flow, &collision->subMesh);
    callCoreMethod(0x64820, flow, &collision->setFlagsPin);
    callCoreMethod(0x1A3C0, flow, &collision->previousBones);
    callCoreMethod(0x1A3C0, flow, &collision->currentBones);
    callCoreMethod(0x29E60, flow, &collision->visibleBones);
    callCoreMethod(0x64820, flow, &collision->setBonesPin);
}

void applyPropPoses(const GameplayFrame& frame)
{
    removeMissingReplicas(spawnedProps, frame.props, frame.propCount);
    for (unsigned i = 0; i < frame.propCount; i++) {
        const PropPose& sample = frame.props[i];

        if (!propOrActorID(sample.id) || sample.body < 0)
            continue;

        if (!validRotation(sample.rotation) || !validPosition(sample.position) ||
            !validRotation(sample.rootRotation) || !validPosition(sample.rootPosition))
            continue;

        uint64_t id = sample.id | clientOwner;
        NLEntity* prop = entityForID(id);

        if (!prop && loadedPropArchetype(sample.archetype))
            prop = spawnReplica(spawnedProps, id, sample.archetype);

        if (!prop || prop->vtable != image + 0xD5C738 || prop->archetypeID != sample.archetype)
            continue;

        NLDynamicCollision* collision = propCollision(prop);
        if (NLTransformComponent* root = entityTransform(prop)) {
            NLTransform pose{};
            memcpy(pose.rotation, sample.rootRotation, sizeof(sample.rootRotation));

            memcpy(pose.position, sample.rootPosition, sizeof(sample.rootPosition));

            setWorldTransform(root, &pose);

            if (collision && !collision->package) {
                // A render-only prop has no physics tick to refresh the mesh's
                // input. Its render pin interpolates both root transforms.
                setPreviousWorldTransform(root, &pose);
                renderProp(collision);
            }
        }

        NLCollisionPackage* package = collision ? collision->package : nullptr;
        if (package && package->resource && (unsigned)sample.body < bodyCount(package)) {
            // A gathered Shield body moves onto the shield collision layer.
            // A pose alone leaves a normal prop in the owner's capsule sweep.
            if (getBodyLayer(package, sample.body) != sample.layer)
                setBodyLayer(package, sample.body, sample.layer);
            if (getBodyGravity(package, sample.body) != (sample.gravity != 0))
                setBodyGravity(package, sample.body, sample.gravity != 0);
            NLTransform pose{};
            memcpy(pose.rotation, sample.rotation, sizeof(sample.rotation));
            memcpy(pose.position, sample.position, sizeof(sample.position));

            setPivot(package, sample.body, &pose);
        }
    }
}

static void createClientScene(Byte*, void* (*)(size_t, size_t));

void initializeLanPhysics()
{
    initializePhysics();
    createClientScene(physicsImage, allocateGameMemory);
}

void clearServerPhysics()
{
    AcquireSRWLockExclusive(&breakLock);
    while (brokenProps) {
        BrokenProp* next = brokenProps->next;
        free(brokenProps);
        brokenProps = next;
    }
    nextBrokenProp = nullptr;
    ReleaseSRWLockExclusive(&breakLock);
    fracturePageTime = 0;
    memset(trackedProps, 0, sizeof(trackedProps));
}

void clearClientPhysics()
{
    memset(spawnedProps, 0, sizeof(spawnedProps));
}

void collectPropPoses(GameplayFrame& frame)
{
    for (TrackedProp& tracked : trackedProps) {
        if (!tracked.id)
            continue;

        NLEntity* prop = entityForID(tracked.id);
        NLCollisionPackage* package = nullptr;
        NLTransformComponent* root = nullptr;

        if (prop) {
            NLDynamicCollision* collision = propCollision(prop);

            if (collision)
                package = collision->package;

            root = entityTransform(prop);
        }

        if (!package || !root || (unsigned)tracked.body >= bodyCount(package)) {
            tracked = {};
            continue;
        }

        PropPose& sample = frame.props[frame.propCount++];
        sample.id = tracked.id & ~serverOwner;
        sample.archetype = prop->archetypeID;
        sample.body = tracked.body;
        sample.layer = getBodyLayer(package, tracked.body);
        sample.gravity = getBodyGravity(package, tracked.body);
        NLTransform pose;

        getPivot(package, &pose, tracked.body);
        memcpy(sample.position, pose.position, sizeof(sample.position));
        memcpy(sample.rotation, pose.rotation, sizeof(sample.rotation));

        getPackageRoot(package, &pose, 1.0f);
        memcpy(sample.rootPosition, pose.position, sizeof(sample.rootPosition));
        memcpy(sample.rootRotation, pose.rotation, sizeof(sample.rootRotation));
    }
}

static void createClientScene(Byte* physics, void* (*allocate)(size_t, size_t))
{
    // moveCapsule can invalidate PhysX's contact cache before each sweep.
    // Use that path on both peers: replay revisits an earlier face of the
    // ledge, while authority reaches it with a different previous contact.
    *(uint16_t*)(physics + 0x1A0E10) = 1;
    tuneStairSweep(physics);
    // Retail physics::init aliases these two scenes. Northlight already loads
    // collision per scene owner, and deinitScenes frees a distinct client scene.
    void*& client = *(void**)(physics + 0x1A0A08);
    if (client == *(void**)(physics + 0x1A0A10)) {
        using Construct = void* (*)(void*, int);
        void* scene = ((Construct)(physics + 0x7D9E0))(allocate(0x20B8, 8), 1);
        ((void (*)(void*))(physics + 0x7E000))(scene);
        client = scene;
    }
}

void resetCapsule(NLCharacterControllerState* state, NLPhysicsController* body, const NLTransform& pose)
{
    callCoreMethod(0xBF260, state, &pose);
    memset(body->velocity, 0, sizeof(body->velocity));
    memset(body->groundVelocity, 0, sizeof(body->groundVelocity));
}
}
