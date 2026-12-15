#include "MultiplayerInternal.h"
#include "PropMotion.h"
#include <intrin.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

namespace lan {

FlushSceneQueries flushSceneQueries;
PhysicsSceneUpdate postUpdateScene;

namespace {

constexpr unsigned propOrderLimit = 16384, propOrderPage = 512;
constexpr size_t dynamicCollisionTable = 0x5BD6E8, addDynamicCollisionReturn = 0x11F582;
constexpr size_t clientSceneSlot = 0x1A0A08, serverSceneSlot = 0x1A0A10;
constexpr unsigned quietSteps = 3;

struct PropOrderPage {
    uint32_t level, total, first, count;
};

struct PendingProp {
    uint64_t id;
    bool ordered;
};

static SRWLOCK propOrderLock = SRWLOCK_INIT;
static uint64_t hostOrder[propOrderLimit], guestOrder[propOrderLimit];
static PendingProp pendingProps[propOrderLimit];
static unsigned hostCount, guestCount, guestTotal, pendingCount;
static uint32_t hostLevel, guestLevel, priorGuestLevel;
static bool recordHost, hostFinished, queueClient, guestFinished, hostOverflow;
static bool serverLoaded, clientLoaded, clientOverflow;
static unsigned hostQuietSteps, clientQuietSteps;
static unsigned sortedCount;
static bool allRequested;
static ULONGLONG waitStarted, settleStarted;
static unsigned pageFirst, pageCount, sentCount;
static uint32_t pageFrames[256];
static bool sentComplete;

void addCollisionPackage(NLCollisionPackage* package)
{
    ((void (*)(NLCollisionPackage*))(physicsImage + addCollisionPackageEntry))(package);
}

NLCollisionPackage* pendingPackage(uint64_t id)
{
    NLEntity* entity = entityForID(id | clientOwner);
    NLComponent* component = entity ? componentWithTable(entity, coreImage + dynamicCollisionTable) : nullptr;
    NLDynamicCollision* collision = component ? (NLDynamicCollision*)component->instance : nullptr;
    return collision && collision->wantsInScene ? collision->package : nullptr;
}

int compareProps(const void* a, const void* b)
{
    uint64_t left = ((const PendingProp*)a)->id, right = ((const PendingProp*)b)->id;
    return (left > right) - (left < right);
}

bool insertPendingProp(uint64_t id)
{
    NLCollisionPackage* package = pendingPackage(id);
    if (!package || package->inScene)
        return false;
    addCollisionPackage(package);
    return package->inScene;
}

void recordProp(uint64_t id)
{
    // If a package was removed and added again during loading, use the
    // position of the final addition, not the position of its old actors.
    for (unsigned i = 0; i < hostCount; i++) {
        if (hostOrder[i] == id) {
            hostCount--;
            memmove(hostOrder + i, hostOrder + i + 1, (hostCount - i) * sizeof(id));
            break;
        }
    }
    if (hostCount < propOrderLimit)
        hostOrder[hostCount++] = id;
    else
        hostOverflow = true;
}

}

void addOrderedCollisionPackage(NLCollisionPackage* package)
{
    if (_ReturnAddress() != coreImage + addDynamicCollisionReturn || !package->owner || !package->owner->state || package->inScene) {
        addCollisionPackage(package);
        return;
    }

    const uint64_t globalID = package->owner->state->globalID;
    const uint64_t role = globalID & serverOwner, id = globalID & ~serverOwner;
    if (!propOrActorID(id)) {
        addCollisionPackage(package);
        return;
    }

    AcquireSRWLockExclusive(&propOrderLock);
    bool deferred = false;
    if (role == clientOwner && queueClient) {
        clientQuietSteps = 0;
        settleStarted = 0;
        if (pendingCount < propOrderLimit) {
            pendingProps[pendingCount++] = {id, false};
            deferred = true;
        } else {
            clientOverflow = true;
        }
    }
    bool record = role == serverOwner && recordHost;
    ReleaseSRWLockExclusive(&propOrderLock);

    if (deferred)
        return;
    addCollisionPackage(package);
    if (role == serverOwner && package->inScene)
        trackServerProp(id);
    if (record && package->inScene) {
        AcquireSRWLockExclusive(&propOrderLock);
        if (recordHost) {
            recordProp(id);
            hostQuietSteps = 0;
        }
        ReleaseSRWLockExclusive(&propOrderLock);
    }
}

void beginServerPropOrder()
{
    AcquireSRWLockExclusive(&propOrderLock);
    if (!++hostLevel)
        ++hostLevel;
    hostCount = pageFirst = pageCount = sentCount = 0;
    hostFinished = hostOverflow = sentComplete = serverLoaded = false;
    hostQuietSteps = 0;
    recordHost = true;
    uint32_t level = hostLevel;
    ReleaseSRWLockExclusive(&propOrderLock);
    beginServerPropMotion(level);
}

void finishServerPropLoad()
{
    AcquireSRWLockExclusive(&propOrderLock);
    serverLoaded = true;
    ReleaseSRWLockExclusive(&propOrderLock);
}

void beginClientPropOrder()
{
    AcquireSRWLockExclusive(&propOrderLock);
    priorGuestLevel = guestLevel;
    guestCount = guestTotal = pendingCount = 0;
    guestFinished = clientLoaded = clientOverflow = false;
    clientQuietSteps = 0;
    sortedCount = UINT_MAX;
    waitStarted = settleStarted = 0;
    queueClient = true;
    ReleaseSRWLockExclusive(&propOrderLock);
    beginClientPropMotion();
}

void finishClientPropLoad()
{
    AcquireSRWLockExclusive(&propOrderLock);
    clientLoaded = true;
    ReleaseSRWLockExclusive(&propOrderLock);
}

bool clientPropOrderPending()
{
    AcquireSRWLockShared(&propOrderLock);
    bool pending = queueClient;
    ReleaseSRWLockShared(&propOrderLock);
    return pending;
}

void clearPropOrder()
{
    AcquireSRWLockExclusive(&propOrderLock);
    queueClient = recordHost = hostFinished = guestFinished = false;
    guestLevel = priorGuestLevel = 0;
    pendingCount = 0;
    ReleaseSRWLockExclusive(&propOrderLock);
    clearPropMotion();
}

static void insertClientPropOrder(void* scene)
{
    AcquireSRWLockExclusive(&propOrderLock);
    if (!queueClient || !clientLoaded) {
        ReleaseSRWLockExclusive(&propOrderLock);
        return;
    }

    bool ready = hosting ? hostFinished && !hostOverflow : guestFinished;
    const ULONGLONG now = GetTickCount64();
    if (!waitStarted)
        waitStarted = now;
    if (clientQuietSteps < quietSteps)
        clientQuietSteps++;

    unsigned count = pendingCount;
    unsigned orderCount = ready ? (hosting ? hostCount : guestTotal) : 0;
    const uint64_t* order = hosting ? hostOrder : guestOrder;
    bool settled = false;
    if (ready && clientQuietSteps == quietSteps) {
        if (sortedCount != count) {
            qsort(pendingProps, count, sizeof(PendingProp), compareProps);
            sortedCount = count;
            allRequested = true;
            for (unsigned i = 0; i < orderCount; i++) {
                const PendingProp key{order[i], false};
                if (!bsearch(&key, pendingProps, count, sizeof(PendingProp), compareProps)) {
                    allRequested = false;
                    break;
                }
            }
        }
        // Travel can activate another batch after the journal arrives. Give
        // missing entries time to show up without waiting forever for host-only props.
        if (!settleStarted)
            settleStarted = now;
        settled = allRequested || now - settleStarted >= 3000;
    }

    if (!settled && !clientOverflow && now - waitStarted < 15000) {
        ReleaseSRWLockExclusive(&propOrderLock);
        return;
    }

    // The first world steps activate streamed object states. This hook runs
    // on the client world thread after those callbacks and before physics.
    queueClient = false;
    bool overflow = clientOverflow, sorted = sortedCount == count;
    uint32_t level = hosting ? hostLevel : guestLevel;
    if (hosting)
        memcpy(guestOrder, hostOrder, orderCount * sizeof(uint64_t));
    ReleaseSRWLockExclusive(&propOrderLock);

    if (!sorted)
        qsort(pendingProps, count, sizeof(PendingProp), compareProps);
    unsigned matched = 0, local = 0;
    for (unsigned i = 0; i < orderCount; i++) {
        const PendingProp key{guestOrder[i], false};
        auto* prop = (PendingProp*)bsearch(&key, pendingProps, count, sizeof(PendingProp), compareProps);
        if (prop) {
            prop->ordered = true;
            matched += insertPendingProp(prop->id);
        }
    }
    for (unsigned i = 0; i < count; i++)
        if (!pendingProps[i].ordered)
            local += insertPendingProp(pendingProps[i].id);

    // Northlight already queued external joint references when requesting
    // these packages. Resolve them now that both endpoints can be in-scene.
    for (unsigned i = 0; i < count; i++) {
        if (i && pendingProps[i - 1].id == pendingProps[i].id)
            continue;
        NLCollisionPackage* package = pendingPackage(pendingProps[i].id);
        if (package && package->inScene)
            ((void (*)(void*, void*, NLCollisionPackage*))(physicsImage + 0x7EE50))(
                scene, package->state, package);
    }

    char message[144];
    sprintf_s(message, "LAN PhysX load %u: %u props inserted in host order (%u host entries), %u local-only%s.",
              level, matched, orderCount, local, !ready ? "; host order unavailable" : overflow ? "; queue full" : "");
    logMessage(message);
}

void flushOrderedSceneQueries(void* scene)
{
    if (_ReturnAddress() == image + 0x5EB781) {
        if (scene == *(void**)(physicsImage + serverSceneSlot)) {
            AcquireSRWLockExclusive(&propOrderLock);
            if (recordHost && serverLoaded && ++hostQuietSteps == quietSteps) {
                recordHost = false;
                hostFinished = true;
            }
            ReleaseSRWLockExclusive(&propOrderLock);
        } else if (scene == *(void**)(physicsImage + clientSceneSlot)) {
            insertClientPropOrder(scene);
            applyPropMotion(scene);
        }
    }
    flushSceneQueries(scene);
}

void postUpdatePropScene(void* scene)
{
    postUpdateScene(scene);
    if (_ReturnAddress() == image + 0x5EB94A && scene == *(void**)(physicsImage + serverSceneSlot))
        capturePropMotion();
}

uint32_t writePropOrder(Byte* target, size_t capacity, uint32_t frame, const NLPeerFrames& peer)
{
    if (frame == peer.acknowledged || capacity < sizeof(PropOrderPage) + sizeof(uint64_t) || !(loadedPlayers.load() & 2))
        return 0;

    AcquireSRWLockExclusive(&propOrderLock);
    if (!hostFinished || hostOverflow || sentComplete) {
        ReleaseSRWLockExclusive(&propOrderLock);
        return 0;
    }

    // An ordinary world-frame ACK proves that the page in that exact frame
    // arrived. Keep sending it until then, even if a newer delta supersedes it.
    for (unsigned i = 0; i < sentCount && i < _countof(pageFrames); i++) {
        if (pageFrames[i] != peer.acknowledged)
            continue;
        pageFirst += pageCount;
        pageCount = sentCount = 0;
        if (pageFirst == hostCount)
            sentComplete = true;
        break;
    }

    unsigned budget = (unsigned)((capacity - sizeof(PropOrderPage)) / sizeof(uint64_t));
    if (!sentCount) {
        unsigned left = hostCount - pageFirst;
        pageCount = min(min(budget, propOrderPage), left);
    }
    uint32_t bytes = 0;
    if (!sentComplete && pageCount <= budget) {
        PropOrderPage page{hostLevel, hostCount, pageFirst, pageCount};
        memcpy(target, &page, sizeof(page));
        memcpy(target + sizeof(page), hostOrder + pageFirst, pageCount * sizeof(uint64_t));
        pageFrames[sentCount++ % _countof(pageFrames)] = frame;
        bytes = (uint32_t)(sizeof(page) + pageCount * sizeof(uint64_t));
    }
    ReleaseSRWLockExclusive(&propOrderLock);
    return bytes;
}

void readPropOrder(const Byte* data, uint32_t size)
{
    PropOrderPage page;
    if (hosting || size < sizeof(page))
        return;
    memcpy(&page, data, sizeof(page));
    if (!page.level || page.total > propOrderLimit || page.first > page.total || page.count > page.total - page.first ||
        page.count > propOrderPage || size != sizeof(page) + page.count * sizeof(uint64_t) || (!page.count && page.total))
        return;

    AcquireSRWLockExclusive(&propOrderLock);
    if (queueClient && !guestFinished && (int32_t)(page.level - priorGuestLevel) > 0) {
        if (!page.first && (int32_t)(page.level - guestLevel) > 0) {
            guestLevel = page.level;
            guestCount = 0;
            guestTotal = page.total;
        }
        if (page.level == guestLevel && page.first == guestCount && page.total == guestTotal) {
            memcpy(guestOrder + guestCount, data + sizeof(page), page.count * sizeof(uint64_t));
            guestCount += page.count;
            guestFinished = guestCount == guestTotal;
        }
    }
    ReleaseSRWLockExclusive(&propOrderLock);
}

void initializeLanPhysics()
{
    initializePhysics();
    Byte* physics = physicsImage;

    // moveCapsule can invalidate PhysX's contact cache before each sweep.
    // Use that path on both peers: replay revisits an earlier face of the
    // ledge, while authority reaches it with a different previous contact.
    *(uint16_t*)(physics + 0x1A0E10) = 1;
    tuneStairSweep(physics);
    // Retail physics::init aliases these two scenes. Northlight already loads
    // collision per scene owner, and deinitScenes frees a distinct client scene.
    void*& client = *(void**)(physics + clientSceneSlot);
    if (client == *(void**)(physics + serverSceneSlot)) {
        using Construct = void* (*)(void*, int);
        void* scene = ((Construct)(physics + 0x7D9E0))(allocateGameMemory(0x20B8, 8), 1);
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
