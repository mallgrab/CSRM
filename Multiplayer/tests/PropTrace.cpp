// Opt-in companion for tracing rigid bodies in the DX11 LAN build.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../MultiplayerInternal.h"
#include "../PropMotion.h"

namespace {

using Byte = unsigned char;
constexpr uint64_t ownerBits = 3ULL << 62;
constexpr unsigned watchLimit = 8;

struct Body {
    const NLCollisionPackage* package;
    void* actor;
    uint64_t id, archetype;
    unsigned role, count;
    uint16_t chunk;
};

struct CachedBody {
    Body body;
    void* userData;
};

struct ActorSample {
    NLPxPose live, target;
    NLVec3 linear, angular;
    Byte flags;
    bool sleeping, hasTarget;
};

struct Shot {
    NLTransform pose;
    float linear[4], angular[4];
    uint64_t id, archetype;
};
static_assert(sizeof(Shot) == 80);

struct Line {
    char text[2048];
    size_t size;
};

struct Hook {
    Byte* slot;
    const void* original;
    const void* replacement;
    DWORD protection;
};

Byte *exe, *core, *physics, *sdk, *lanImage;
HANDLE logFile = INVALID_HANDLE_VALUE, watchMapping;
volatile LONG64* watchIDs;
SRWLOCK cacheLock = SRWLOCK_INIT;
CachedBody cached[2][watchLimit];
volatile LONG linesWritten;
bool checkedLan, shotBuild;

using SceneCall = void (*)(void*);
using PoseCall = NLTransform* (*)(const NLCollisionPackage*, NLTransform*, int);
using BuildDelta = void (*)(NLWorldFacade*, unsigned, unsigned, NLStream*, int,
                            const NLManagerMask*, const NLManagerMask*);
using ApplyDelta = bool (*)(NLWorldFacade*, unsigned, unsigned, unsigned, NLStream*, int);
using AIFrame = void (*)(void*, float);
BuildDelta originalBuildDelta;
ApplyDelta originalApplyDelta;
lan::InGameAction originalInGameAction;

NLGlobalIDMap* (*getIDMap)();
void* (*getObject)(const NLGlobalIDMap*, const uint64_t*);

void append(Line& line, const char* format, ...)
{
    va_list args;
    va_start(args, format);
    int written = _vsnprintf_s(line.text + line.size, sizeof(line.text) - line.size, _TRUNCATE, format, args);
    va_end(args);
    line.size += written < 0 ? sizeof(line.text) - line.size - 1 : (size_t)written;
}

void write(Line& line)
{
    LONG number = InterlockedIncrement(&linesWritten);
    if (number > 100001)
        return;
    if (number == 100001)
        line = {"event=trace-limit", sizeof("event=trace-limit") - 1};

    line.text[line.size++] = '\n';
    DWORD written;
    WriteFile(logFile, line.text, (DWORD)line.size, &written, nullptr);
}

void timeFields(Line& line, unsigned role)
{
    LARGE_INTEGER time;
    QueryPerformanceCounter(&time);
    auto times = *(const Byte***)(exe + 0xCE0CD8);
    const Byte* clock = times[role - 1];
    append(line, "qpc=%lld\tthread=%lu\trole=%u\ttick=%u\tclockFrame=%u",
           time.QuadPart, GetCurrentThreadId(), role,
           clock ? *(const uint32_t*)(clock + 48) : 0, clock ? *(const uint32_t*)(clock + 80) : 0);
}

Line begin(const char* event, const Body& body)
{
    Line line{};
    timeFields(line, body.role);
    append(line, "\tevent=%s\tid=%016llx\tarchetype=%016llx\tbody=0\tbodies=%u\tchunk=%u\tpackage=%p\tactor=%p",
           event, body.id, body.archetype, body.count, (unsigned)body.chunk, body.package, body.actor);
    return line;
}

void pose(Line& line, const char* field, const float* p, const float* q)
{
    append(line, "\t%s=%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g",
           field, p[0], p[1], p[2], q[0], q[1], q[2], q[3]);
}

void state(Line& line, const char* field, const ActorSample& sample)
{
    const auto& live = sample.live;
    const auto& target = sample.target;
    append(line, "\t%sMode=%u\t%sSleep=%u\t%sTargetValid=%u", field, sample.flags, field,
           (unsigned)sample.sleeping, field, (unsigned)sample.hasTarget);
    pose(line, field, live.position, live.rotation);
    if (sample.hasTarget)
        append(line, "\t%sTarget=%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g", field,
               target.position[0], target.position[1], target.position[2],
               target.rotation[0], target.rotation[1], target.rotation[2], target.rotation[3]);
    append(line, "\t%sV=%.9g,%.9g,%.9g\t%sW=%.9g,%.9g,%.9g", field,
           sample.linear.x, sample.linear.y, sample.linear.z, field,
           sample.angular.x, sample.angular.y, sample.angular.z);
}

void returnSite(Line& line, const char* field, const void* address)
{
    const struct { Byte* base; size_t size; const char* name; } modules[] = {
        {exe, 0x12A0000, "exe"}, {core, 0x8E1000, "core"}, {physics, 0x1BA000, "physics"},
        {sdk, 0x20C000, "sdk"}, {lanImage, 0xE7000, "lan"},
    };
    for (const auto& module : modules) {
        size_t offset = (uintptr_t)address - (uintptr_t)module.base;
        if (module.base && offset < module.size) {
            append(line, "\t%s=%s+%06zx", field, module.name, offset);
            return;
        }
    }
    append(line, "\t%s=%p", field, address);
}

ActorSample sampleActor(void* actor)
{
    ActorSample sample{};
    const auto methods = *(const Byte***)actor;
    ((NLPxPose* (*)(void*, NLPxPose*))methods[20])(actor, &sample.live);
    ((Byte* (*)(void*, Byte*))methods[47])(actor, &sample.flags);
    sample.sleeping = ((bool (*)(void*))methods[62])(actor);
    sample.hasTarget = (sample.flags & 1) && ((bool (*)(void*, NLPxPose*))methods[55])(actor, &sample.target);
    ((NLVec3* (*)(void*, NLVec3*))methods[37])(actor, &sample.linear);
    ((NLVec3* (*)(void*, NLVec3*))methods[39])(actor, &sample.angular);
    return sample;
}

uint64_t watched(unsigned slot)
{
    return (uint64_t)InterlockedCompareExchange64(watchIDs + slot, 0, 0);
}

unsigned watch(uint64_t id, bool add)
{
    if (!id)
        return watchLimit;
    for (unsigned i = 0; i < watchLimit; ++i) {
        uint64_t existing = add ? InterlockedCompareExchange64(watchIDs + i, (LONG64)id, 0) : watched(i);
        if (existing == id || (add && !existing))
            return i;
        if (!existing)
            break;
    }
    return watchLimit;
}

Body packageBody(const NLCollisionPackage* package)
{
    if (!package || !package->inScene || !package->owner || !package->owner->state || !package->bodies.count)
        return {};
    const NLEntity* owner = package->owner->state;
    uint64_t id = owner->globalID & ~ownerBits;
    unsigned ownership = (unsigned)(owner->globalID >> 62);
    void* actor = *(void* const*)package->bodies.data;
    if (ownership < 2 || (id & 0x3fff) != 0x9c || *(const Byte**)actor != sdk + 0x1AF270)
        return {};
    using Chunks = const uint16_t* (*)(const void*, int);
    uint16_t chunk = *((Chunks)(physics + 0x0049A0))(package->state, 0);
    return {package, actor, id, owner->archetypeID, ownership - 1, package->bodies.count, chunk};
}

Body findBody(uint64_t id, unsigned role, const NLDynamicCollision** view)
{
    const NLGlobalIDMap* map = getIDMap();
    uint64_t fullID = id | ((uint64_t)(role + 1) << 62);
    const NLEntity* entity = map ? (const NLEntity*)getObject(map, &fullID) : nullptr;
    if (entity) {
        const auto components = (NLComponent* const*)entity->components.data;
        for (size_t i = 0; i < entity->components.count; ++i) {
            if (components[i]->vtable == core + 0x5BD6E8) {
                *view = (const NLDynamicCollision*)components[i]->instance;
                return packageBody(*view ? (*view)->package : nullptr);
            }
        }
    }
    return {};
}

void cacheBody(unsigned role, unsigned slot, const Body& body)
{
    AcquireSRWLockExclusive(&cacheLock);
    cached[role - 1][slot] = {body, body.actor ? ((void**)body.actor)[2] : nullptr};
    ReleaseSRWLockExclusive(&cacheLock);
}

Body actorBody(void* actor, const void* caller)
{
    if (!watched(0))
        return {};
    void* userData = ((void**)actor)[2];
    Body body{};
    AcquireSRWLockShared(&cacheLock);
    for (const auto& role : cached) {
        for (const auto& entry : role) {
            if (entry.body.actor == actor && entry.userData == userData)
                body = entry.body;
        }
    }
    ReleaseSRWLockShared(&cacheLock);
    // At these two sites the actor came from a live Northlight package.
    // Its userData is the same package link native active-actor recording uses.
    if (!body.actor && userData && (caller == physics + 0x088748 || caller == physics + 0x0886EE)) {
        body = packageBody(*(const NLCollisionPackage* const*)userData);
        if (body.actor != actor || watch(body.id, false) == watchLimit)
            return {};
    }
    return body;
}

void traceWrite(Line& line, const void* caller)
{
    returnSite(line, "caller", caller);
    void* stack[5];
    USHORT count = CaptureStackBackTrace(1, _countof(stack), stack, nullptr);
    for (USHORT i = 0; i + 1 < count; ++i) {
        if (stack[i] == caller) {
            returnSite(line, "via", stack[i + 1]);
            if (i + 2 < count)
                returnSite(line, "from", stack[i + 2]);
            break;
        }
    }
}

void tracePoseWrite(void* actor, const NLPxPose* target, bool kinematic, bool wake, const void* caller)
{
    Body body = actorBody(actor, caller);
    Line line;
    if (body.actor) {
        line = begin(kinematic ? "set-target" : "set-global", body);
        traceWrite(line, caller);
        pose(line, "requested", target->position, target->rotation);
        state(line, "before", sampleActor(actor));
    }

    if (kinematic)
        ((void (*)(void*, const NLPxPose*))(sdk + 0x04AE20))(actor, target);
    else
        ((void (*)(void*, const NLPxPose*, bool))(sdk + 0x04A9E0))(actor, target, wake);

    if (body.actor) {
        state(line, "after", sampleActor(actor));
        write(line);
    }
}

void setGlobalPose(void* actor, const NLPxPose* target, bool wake)
{
    tracePoseWrite(actor, target, false, wake, _ReturnAddress());
}

void setKinematicTarget(void* actor, const NLPxPose* target)
{
    tracePoseWrite(actor, target, true, false, _ReturnAddress());
}

void addForce(void* actor, const NLVec3* force, unsigned mode, bool wake)
{
    const void* caller = _ReturnAddress();
    ((void (*)(void*, const NLVec3*, unsigned, bool))(sdk + 0x04C030))(actor, force, mode, wake);
    if (caller == physics + 0x0F42EF && mode == 1) {
        Body body = actorBody(actor, caller);
        if (body.actor) {
            Line line = begin("point-impulse", body);
            traceWrite(line, caller);
            append(line, "\tforce=%.9g,%.9g,%.9g", force->x, force->y, force->z);
            write(line);
        }
    }
}

void startWatching(const char* event, const NLCollisionPackage* package)
{
    Body body = packageBody(package);
    if (body.role != 2)
        return;
    unsigned slot = watch(body.id, true);
    if (slot < watchLimit) {
        cacheBody(body.role, slot, body);
        Line line = begin(event, body);
        state(line, "live", sampleActor(body.actor));
        write(line);
    }
}

float getMass(const NLCollisionPackage* package, int bodyIndex)
{
    if (_ReturnAddress() == exe + 0x34B9D6 && bodyIndex == 0)
        startWatching("impulse-request", package);
    return ((float (*)(const NLCollisionPackage*, int))(physics + 0x08B210))(package, bodyIndex);
}

void findMaterials(const NLCollisionPackage* package, uint16_t chunk, void* materials)
{
    ((void (*)(const NLCollisionPackage*, uint16_t, void*))(physics + 0x08C5E0))(package, chunk, materials);
    if (_ReturnAddress() == exe + 0x0C6213)
        startWatching("launch-selection", package);
}

void setLinearVelocity(NLCollisionPackage* package, int bodyIndex, const float* velocity)
{
    const void* caller = _ReturnAddress();
    ((void (*)(NLCollisionPackage*, int, const float*))(physics + 0x088FC0))(package, bodyIndex, velocity);
    if (bodyIndex == 0 && (caller == exe + 0x0C0291 || caller == exe + 0x0BE752)) {
        Body body = packageBody(package);
        if (body.actor) {
            Line line = begin("launch-velocity", body);
            returnSite(line, "caller", caller);
            append(line, "\tvelocity=%.9g,%.9g,%.9g", velocity[0], velocity[1], velocity[2]);
            state(line, "live", sampleActor(body.actor));
            write(line);
        }
    }
}

void recorded(Line& line, const NLCollisionPackage* package)
{
    NLTransform previous, current;
    ((PoseCall)(physics + 0x004AB0))(package, &previous, 0);
    ((PoseCall)(physics + 0x004AE0))(package, &current, 0);
    pose(line, "previous", previous.position, previous.rotation);
    pose(line, "current", current.position, current.rotation);
}

void observeBody(const char* event, const Body& body, const NLDynamicCollision* view, bool fixedStep)
{
    Line line = begin(event, body);
    if (fixedStep) {
        state(line, "live", sampleActor(body.actor));
    } else {
        const Byte* clock = (*(const Byte***)(exe + 0xCE0CD8))[0];
        const float fraction = *(const float*)(clock + 76);
        append(line, "\tfraction=%.9g", fraction);
        if (body.count == 1) {
            NLTransform mesh;
            using MeshPose = NLTransform* (*)(const NLCollisionPackage*, NLTransform*, float);
            ((MeshPose)(physics + 0x086A90))(body.package, &mesh, fraction);
            pose(line, "nativeMesh", mesh.position, mesh.rotation);
        }
    }
    recorded(line, body.package);
    pose(line, fixedStep ? "cachedMesh" : "mesh", view->renderWorld.position, view->renderWorld.rotation);
    write(line);
}

void inGameAction(NLInGameState* inGame, const uint32_t* action)
{
    bool presentation = *action == *(const uint32_t*)(exe + 0x11902B0);
    originalInGameAction(inGame, action);
    if (!presentation)
        return;
    for (unsigned i = 0; i < watchLimit; ++i) {
        uint64_t id = watched(i);
        if (!id)
            break;
        const NLDynamicCollision* view = nullptr;
        Body body = findBody(id, 1, &view);
        if (body.actor)
            observeBody("presentation", body, view, false);
    }
}

void setPrevious(NLCollisionPackage* package, int bodyIndex, const NLTransform* value)
{
    ((void (*)(NLCollisionPackage*, int, const NLTransform*))(physics + 0x088D60))(package, bodyIndex, value);
    if (bodyIndex == 0 && watched(0)) {
        Body body = packageBody(package);
        if (body.actor && watch(body.id, false) < watchLimit) {
            Line line = begin("write-previous", body);
            traceWrite(line, _ReturnAddress());
            pose(line, "requested", value->position, value->rotation);
            recorded(line, package);
            write(line);
        }
    }
}

void sceneSamples(const char* event, void* scene)
{
    unsigned role = scene == *(void**)(physics + 0x1A0A10) ? 2 : scene == *(void**)(physics + 0x1A0A08) ? 1 : 0;
    if (!role)
        return;
    for (unsigned i = 0; i < watchLimit; ++i) {
        uint64_t id = watched(i);
        if (!id)
            break;
        const NLDynamicCollision* view = nullptr;
        Body body = findBody(id, role, &view);
        cacheBody(role, i, body);
        if (event && body.actor)
            observeBody(event, body, view, true);
    }
}

void writesDisallowed(void* scene, bool disallow)
{
    if (disallow && _ReturnAddress() == exe + 0x5EB6ED)
        sceneSamples(nullptr, scene);
    ((void (*)(void*, bool))(physics + 0x07DF20))(scene, disallow);
}

void waitUntilDone(void* scene)
{
    ((SceneCall)(physics + 0x07DE70))(scene);
    if (_ReturnAddress() == exe + 0x5EB941)
        sceneSamples("post-step", scene);
}

// These fields are read only for the v21 binary that was used in the prop tests.
Shot shotSample(bool authority, uint32_t* frame)
{
    const Byte* data = lanImage + (authority ? 0x0338F0 : 0x0342C0);
    auto lock = (SRWLOCK*)(lanImage + 0x034C90);
    AcquireSRWLockShared(lock);
    *frame = *(const uint32_t*)data;
    Shot shot{};
    if (data[6] == 21)
        memcpy(&shot, data + 0x980, sizeof(shot));
    ReleaseSRWLockShared(lock);
    return shot;
}

void logShot(const char* event, unsigned role, unsigned from, unsigned frame, const Shot& shot)
{
    if (!watched(0))
        return;
    Line line{};
    timeFields(line, role);
    append(line, "\tevent=%s\tfromFrame=%u\tworldFrame=%u\tid=%016llx\tarchetype=%016llx",
           event, from, frame, shot.id, shot.archetype);
    if (shot.id)
        pose(line, "sample", shot.pose.position, shot.pose.rotation);
    write(line);
}

void finishAI(void* manager, float delta)
{
    ((AIFrame)(lanImage + 0x0090F0))(manager, delta);
    uint32_t frame;
    Shot shot = shotSample(true, &frame);
    watch(shot.id, true);
    logShot("capture", 2, 0, frame, shot);
}

void logMotion(const char* event, unsigned role, unsigned frame, const Byte* data, size_t length)
{
    using namespace lan;
    if (!watched(0) || length < sizeof(FrameFooter))
        return;
    FrameFooter footer;
    memcpy(&footer, data + length - sizeof(footer), sizeof(footer));
    if (footer.magic != frameMagic || footer.size > length - sizeof(footer) ||
        footer.propMotionSize > length - sizeof(footer) - footer.size ||
        footer.propMotionSize < sizeof(PropMotionHeader))
        return;
    const Byte* page = data + length - sizeof(footer) - footer.size - footer.propMotionSize;
    PropMotionHeader header;
    memcpy(&header, page, sizeof(header));
    if (header.pickupSize && header.pickupSize != sizeof(LaunchPickupHint))
        return;
    size_t poseEnd = sizeof(header) + header.topologySize + header.poseCount * sizeof(PropMotionSample);
    size_t bodySize = poseEnd + header.pickupSize;
    if (bodySize > footer.propMotionSize || (footer.propMotionSize - bodySize) % sizeof(LaunchNotice))
        return;
    if (header.topologySize >= sizeof(TopologyHeader)) {
        TopologyHeader topology;
        memcpy(&topology, page + sizeof(header), sizeof(topology));
        if (watch(topology.id, false) < watchLimit) {
            Line line{};
            timeFields(line, role);
            append(line, "\tevent=%s-topology\tworldFrame=%u\tcaptureTick=%u\tlevel=%u\tid=%016llx\tbodies=%u\tchunks=%u",
                   event, frame, topology.tick, header.level, topology.id, topology.bodyCount, topology.chunkCount);
            write(line);
        }
    }
    const Byte* poses = page + sizeof(header) + header.topologySize;
    for (unsigned i = 0; i < header.poseCount; i++) {
        PropMotionSample sample;
        memcpy(&sample, poses + i * sizeof(sample), sizeof(sample));
        if (watch(sample.id, false) == watchLimit)
            continue;
        Line line{};
        timeFields(line, role);
        append(line, "\tevent=%s-motion\tworldFrame=%u\tcaptureTick=%u\tlevel=%u\tid=%016llx\tchunk=%u\tbodies=%u\tlayer=%u\tpacketBytes=%zu",
               event, frame, sample.tick, header.level, sample.id, sample.chunk, sample.bodyCount, sample.layer, length);
        pose(line, "sample", sample.pose.position, sample.pose.rotation);
        write(line);
    }
    if (header.pickupSize) {
        LaunchPickupHint hint;
        memcpy(&hint, page + poseEnd, sizeof(hint));
        if (watch(hint.body.id, false) < watchLimit) {
            Line line{};
            timeFields(line, role);
            append(line, "\tevent=%s-pickup-hint\tworldFrame=%u\tcaptureTick=%u\tlevel=%u\tid=%016llx\tchunk=%u",
                   event, frame, hint.body.tick, header.level, hint.body.id, hint.body.chunk);
            write(line);
        }
    }
    for (size_t offset = bodySize; offset < footer.propMotionSize; offset += sizeof(LaunchNotice)) {
        LaunchNotice notice;
        memcpy(&notice, page + offset, sizeof(notice));
        if (role == 2 && notice.phase == launchHeld)
            watch(notice.id, true);
        Line line{};
        timeFields(line, role);
        append(line, "\tevent=%s-launch\tworldFrame=%u\tcaptureTick=%u\tlevel=%u\tid=%016llx\tchunk=%u\tserial=%u\tphase=%u",
               event, frame, notice.tick, header.level, notice.id, notice.chunk, notice.serial, (unsigned)notice.phase);
        write(line);
    }
}

void buildDelta(NLWorldFacade* facade, unsigned from, unsigned to, NLStream* packet, int role,
                const NLManagerMask* enabled, const NLManagerMask* initial)
{
    originalBuildDelta(facade, from, to, packet, role, enabled, initial);
    if (!shotBuild) {
        logMotion("send", role, to, packet->data, packet->cursor - packet->data);
        return;
    }
    if (!watched(0) || role != 2 || packet->cursor - packet->data < 12)
        return;

    const Byte* footer = packet->cursor - 12;
    uint32_t size, magic;
    memcpy(&size, footer, sizeof(size));
    memcpy(&magic, footer + 8, sizeof(magic));
    if (magic != 0x4D525343 || size < 384 || size > 0x9D0 || size > (size_t)(footer - packet->data))
        return;

    Shot shot{};
    if (size % 64 == 16)
        memcpy(&shot, footer - sizeof(shot), sizeof(shot));
    logShot("send", 2, from, to, shot);
}

bool applyDelta(NLWorldFacade* facade, unsigned from, unsigned to, unsigned input, NLStream* packet, int role)
{
    bool applied = originalApplyDelta(facade, from, to, input, packet, role);
    if (applied && role == 1 && !shotBuild) {
        logMotion("receive", role, to, packet->data, packet->written ? packet->written : packet->capacity);
    } else if (applied && role == 1) {
        uint32_t frame;
        Shot shot = shotSample(false, &frame);
        if (frame == to) {
            watch(shot.id, true);
            logShot("receive", 1, from, to, shot);
        }
    }
    return applied;
}

bool patchSlots(Hook* hooks, size_t count)
{
    for (size_t i = 0; i < count; ++i)
        if (*(const void**)hooks[i].slot != hooks[i].original)
            return false;

    size_t ready = 0;
    while (ready < count && VirtualProtect(hooks[ready].slot, sizeof(void*), PAGE_READWRITE, &hooks[ready].protection))
        ++ready;
    const bool success = ready == count;
    if (success)
        for (size_t i = 0; i < count; ++i)
            InterlockedExchangePointer((void* volatile*)hooks[i].slot, (void*)hooks[i].replacement);
    while (ready) {
        const Hook& hook = hooks[--ready];
        DWORD unused;
        VirtualProtect(hook.slot, sizeof(void*), hook.protection, &unused);
    }
    return success;
}

bool matches(const Byte* base, DWORD timestamp, DWORD size)
{
    if (!base)
        return false;
    const auto dos = (const IMAGE_DOS_HEADER*)base;
    const auto pe = (const IMAGE_NT_HEADERS64*)(base + dos->e_lfanew);
    return pe->FileHeader.TimeDateStamp == timestamp && pe->OptionalHeader.SizeOfImage == size;
}

void armLanTrace()
{
    checkedLan = true;
    lanImage = (Byte*)GetModuleHandleW(L"ControlMultiplayer.dll");
    // Older builds don't observe Launch's native velocity write themselves.
    // Install this only after LAN has had a chance to claim the import.
    Hook velocity = {exe + 0xCDCE50, physics + 0x088FC0, (const void*)setLinearVelocity, 0};
    patchSlots(&velocity, 1);
    bool sending = false, receiving = false, presentation = false;
    shotBuild = matches(lanImage, 0x6B1E2DF7, 0xE7000);
    if (shotBuild) {
        originalBuildDelta = (BuildDelta)(lanImage + 0x01F060);
        originalApplyDelta = (ApplyDelta)(lanImage + 0x01ECE0);
        originalInGameAction = (lan::InGameAction)(lanImage + 0x0091D0);
        Hook authority[] = {
            {exe + 0xCDAC08, lanImage + 0x00168B, (const void*)finishAI, 0},
            {exe + 0xCDCC28, lanImage + 0x0017E4, (const void*)buildDelta, 0},
        };
        Hook replica = {exe + 0xCDCB00, lanImage + 0x001122, (const void*)applyDelta, 0};
        Hook view = {exe + 0xD75060, lanImage + 0x001447, (const void*)inGameAction, 0};
        sending = patchSlots(authority, _countof(authority));
        receiving = patchSlots(&replica, 1);
        presentation = patchSlots(&view, 1);
    } else if (lanImage) {
        originalBuildDelta = *(BuildDelta*)(exe + 0xCDCC28);
        originalApplyDelta = *(ApplyDelta*)(exe + 0xCDCB00);
        originalInGameAction = *(lan::InGameAction*)(exe + 0xD75060);
        Hook hooks[] = {
            {exe + 0xCDCC28, (const void*)originalBuildDelta, (const void*)buildDelta, 0},
            {exe + 0xCDCB00, (const void*)originalApplyDelta, (const void*)applyDelta, 0},
            {exe + 0xD75060, (const void*)originalInGameAction, (const void*)inGameAction, 0},
        };
        bool* installed[] = {&sending, &receiving, &presentation};
        for (unsigned i = 0; i < _countof(hooks); i++) {
            MEMORY_BASIC_INFORMATION memory;
            if (VirtualQuery(hooks[i].original, &memory, sizeof(memory)) && memory.AllocationBase == lanImage)
                *installed[i] = patchSlots(hooks + i, 1);
        }
    }

    Line line{};
    append(line, "event=lan-hooks\tsend=%u\treceive=%u\tpresentation=%u",
           (unsigned)sending, (unsigned)receiving, (unsigned)presentation);
    write(line);
}

void startStep(void* scene)
{
    if (_ReturnAddress() == exe + 0x5EB888) {
        if (!checkedLan)
            armLanTrace();
        sceneSamples("pre-step", scene);
    }
    ((SceneCall)(physics + 0x07DCC0))(scene);
}

void initialize()
{
    wchar_t traceName[80];
    DWORD length = GetEnvironmentVariableW(L"CSRM_PROP_TRACE", traceName, _countof(traceName));
    if (!length || length >= _countof(traceName))
        return;

    exe = (Byte*)GetModuleHandleW(nullptr);
    core = (Byte*)GetModuleHandleW(L"coregame_rmdwin7_f.dll");
    physics = (Byte*)GetModuleHandleW(L"physics_rmdwin7_f.dll");
    sdk = (Byte*)GetModuleHandleW(L"physx3_x64.dll");
    HMODULE rl = GetModuleHandleW(L"rl_rmdwin7_f.dll");
    if (!matches(exe, 0x5D63A177, 0x12A0000) || !matches(core, 0x5D63A089, 0x8E1000) ||
        !matches(physics, 0x5D63A01A, 0x1BA000) || !matches(sdk, 0x5D1B34DA, 0x20C000) ||
        !matches((const Byte*)rl, 0x5D639FB7, 0x3D4000))
        return;

    getIDMap = (decltype(getIDMap))GetProcAddress(rl, "?getInstance@GlobalIDMap@r@@SAPEAV12@XZ");
    getObject = (decltype(getObject))GetProcAddress(rl, "?getPointer@GlobalIDMap@r@@QEBAPEAXAEBVGlobalID@2@@Z");
    if (!getIDMap || !getObject)
        return;

    wchar_t path[120];
    swprintf_s(path, L"Local\\CSRMControlPropTrace-%ls", traceName);
    watchMapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, watchLimit * sizeof(LONG64), path);
    if (!watchMapping)
        return;
    watchIDs = (volatile LONG64*)MapViewOfFile(watchMapping, FILE_MAP_WRITE, 0, 0, watchLimit * sizeof(LONG64));
    if (!watchIDs)
        return;

    wchar_t idText[24];
    length = GetEnvironmentVariableW(L"CSRM_PROP_TRACE_ID", idText, _countof(idText));
    if (length && length < _countof(idText)) {
        wchar_t* end;
        uint64_t id = _wcstoui64(idText, &end, 16) & ~ownerBits;
        if (!*end && (id & 0x3fff) == 0x9c)
            watch(id, true);
    }

    swprintf_s(path, L"ControlPropTrace-%lu.tsv", GetCurrentProcessId());
    logFile = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (logFile == INVALID_HANDLE_VALUE)
        return;

    Hook hooks[] = {
        {sdk + 0x1AF270 + 168, sdk + 0x04A9E0, (const void*)setGlobalPose, 0},
        {sdk + 0x1AF270 + 432, sdk + 0x04AE20, (const void*)setKinematicTarget, 0},
        {sdk + 0x1AF270 + 328, sdk + 0x04C030, (const void*)addForce, 0},
        {exe + 0xCDCF28, physics + 0x08B210, (const void*)getMass, 0},
        {exe + 0xCDCF48, physics + 0x08C5E0, (const void*)findMaterials, 0},
        {exe + 0xCDCF60, physics + 0x088D60, (const void*)setPrevious, 0},
        {core + 0x58C820, physics + 0x088D60, (const void*)setPrevious, 0},
        {exe + 0xCDCD58, physics + 0x07DF20, (const void*)writesDisallowed, 0},
        {exe + 0xCDCD10, physics + 0x07DCC0, (const void*)startStep, 0},
        {exe + 0xCDCD00, physics + 0x07DE70, (const void*)waitUntilDone, 0},
    };
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    Line line{};
    append(line, "event=native-hooks\tinstalled=%u\tpid=%lu\tqpcFrequency=%lld",
           (unsigned)patchSlots(hooks, _countof(hooks)), GetCurrentProcessId(), frequency.QuadPart);
    write(line);
}

}

BOOL WINAPI DllMain(HINSTANCE dll, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(dll);
        initialize();
    }
    return TRUE;
}
