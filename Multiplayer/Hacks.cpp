#include "Hacks.h"
#include "MultiplayerInternal.h"
#include "PropMotion.h"
#include <intrin.h>
#include <string.h>
#include <math.h>
#include <string>

namespace lan {

LoadPage loadPage;

constexpr size_t jumpStarted = 0x11902F8, jumpFinished = 0x11902FC;
constexpr size_t windowFocusCheck = 0xA9C28, windowMinimizeCheck = 0xA9C84;

struct AnimationSource {
    Byte reserved[40];
    int* clipIndex;
    Byte reserved2[160];
    NLVector clips;
};

typedef void (*AnimationChanged)(AnimationSource*);

struct AnimationPin {
    Byte reserved[112];
    AnimationChanged changed;
};

void loadLanPage(NLPage* page)
{
    constexpr size_t splashPageVtable = 0xD8E4F8;
    // Cancelling the LAN launch's skipped splash scripts can leave pause blank.
    NLStartupOptions* options = at<NLStartupOptions*>(startupOptionsPtr);
    if (page->vtable == image + splashPageVtable && options && options->skipToMenu)
        return;
    loadPage(page);
}

void setupLanTimeline(NLTimelineComponent* timeline)
{
    // Both host threads build tracks from the same subtitle resource. Its
    // timed lines are allocated lazily by the first dialogue event.
    static SRWLOCK setupLock = SRWLOCK_INIT;

    AcquireSRWLockExclusive(&setupLock);
    callStateMethod(setupTimeline, timeline);
    ReleaseSRWLockExclusive(&setupLock);
}

void enableLevelManager(NLManagerMask* mask, Byte manager)
{
    // The retail campaign has spawned archetypes without a usable client
    // property table. This import is used only for the host's per-client
    // subscription mask. Leave those entities local to the server.
    constexpr Byte spawnedObjects = 2;

    if (manager == spawnedObjects)
        return;

    // ManagerReady is per peer. A reloaded layer may reuse a manager whose
    // initial frame was acknowledged in the previous round.
    NLPeerFrames* peer = CONTAINING_RECORD(mask, NLPeerFrames, enabled);
    enableManager(&peer->needsInitialFrame, manager);
    enableManager(mask, manager);
}

void queueServerInput(NLGameServerController* controller, void* packets)
{
    // Admission and refill share one native target. Keep room for a burst
    // (2 * target + 1), but resume playout once the normal reserve is ready.
    int target = controller->inputBufferTarget;
    if (controller->base.clientIndex > 0 && target == 1) {
        controller->inputBufferTarget = 8;
        if (controller->queuedInputs > 1)
            controller->waitingForInput = false;
    }
    readReplayInputQueue(controller, packets);
    controller->inputBufferTarget = target;
}

bool allowBackgroundWindow(const void* condition)
{
    const void* caller = _ReturnAddress();

    if (caller == coreImage + windowFocusCheck || caller == coreImage + windowMinimizeCheck)
        return true;

    return ((GameCondition)(image + developerMode))(condition);
}

void dispatchClientAction(NLGameClient* client, const uint32_t* action)
{
    // Both the window and the platform send ActionPLMConstrained on focus
    // loss. In-game it sends a session-wide pause RPC, even from a guest.
    if (action != &at<uint32_t>(focusLost))
        sendClientAction(client, action);
}

void dispatchServerAction(NLGameServer* server, const uint32_t* action, void* parameters)
{
    // Campaign jump points post to both state machines, even on a guest.
    // Its client handles the jump; there is no running local server for it.
    if ((action == &at<uint32_t>(jumpStarted) || action == &at<uint32_t>(jumpFinished)) &&
        (!server || !serverRunning(server)))
        return;

    sendServerAction(server, action, parameters);
}

void updateGuestSound(NLSoundManager* sound)
{
    if (at<void*>(serverCharacters)) {
        callStateMethod(soundUpdate, sound);
    } else {
        // The second half of GameSoundManager::update reads the local server's
        // enemy list for combat music and dialogue. Listener, ambience and
        // playback still update on the client.
        callStateMethod(updateSoundParameters, sound);
    }
}

using SetDialogueVariable = void (*)(void*, const char*, int);
static SetDialogueVariable setDialogueVariable;

static void setCombatDialogueVariable(void* manager, const char* name, int count)
{
    // Audio can tick while the episode's dialogue singleton is unloaded.
    if (manager || _ReturnAddress() != image + 0x3A5DD6)
        setDialogueVariable(manager, name, count);
}

bool installCombatDialogueGuard()
{
    constexpr size_t slot = 0xCDB638;
    WritableRegion entry(slot, sizeof(SetDialogueVariable));
    if (!entry.writable)
        return false;
    setDialogueVariable = at<SetDialogueVariable>(slot);
    at<SetDialogueVariable>(slot) = &setCombatDialogueVariable;
    return true;
}

bool useLocalPresentationCharacter()
{
    // These are RIP-relative loads in the retail HUD and inventory bindings.
    // Redirect just their source, not the process-wide server manager. The
    // client manager already tracks the locally assigned Jesse.
    constexpr size_t reads[] = {
        0x1F973F, // CameraSetManager chooses the retail aim/ability camera from this player
        0x3A9E6F, // stock page fade waits for the character's outfit and weapon
        0x34C68C, // Melee queries target positions in the local character manager.
        0x577F4A, 0x5780C9, 0x578114, 0x5794D9,
        0x58DF38, 0x58DF8A, 0x58DFAE, 0x58EE4C, 0x58F2BF, 0x58F7EE,
        0x596596, 0x596A36, 0x59F921, 0x5A0446, 0x5A5F11, 0x5A6464, 0x5A6764, 0x5A6882
    };

    for (size_t rva : reads) {
        int32_t displacement;
        memcpy(&displacement, image + rva + 3, 4);

        if (image[rva + 1] != 0x8B || rva + 7 + displacement != serverCharacters)
            return false;
    }

    constexpr size_t systems[] = {0x58F616, 0x58F76A};

    for (size_t rva : systems) {
        if (image[rva] != 0xB9 || at<uint32_t>(rva + 1) != 2)
            return false;
    }

    size_t size = reads[_countof(reads) - 1] + 7 - reads[3];
    WritableRegion camera(reads[0], 7, image, PAGE_EXECUTE_READWRITE);
    WritableRegion fade(reads[1], 7, image, PAGE_EXECUTE_READWRITE);
    WritableRegion targets(reads[2], 7, image, PAGE_EXECUTE_READWRITE);
    WritableRegion models(reads[3], size, image, PAGE_EXECUTE_READWRITE);

    if (!camera.writable || !fade.writable || !targets.writable || !models.writable)
        return false;

    for (size_t rva : reads) {
        int32_t displacement = (int32_t)(clientCharacters - (rva + 7));
        memcpy(image + rva + 3, &displacement, 4);
    }

    for (size_t rva : systems)
        image[rva + 1] = 1; // local mission flow systems

    FlushInstructionCache(GetCurrentProcess(), image + reads[0], 7);
    FlushInstructionCache(GetCurrentProcess(), image + reads[1], 7);
    FlushInstructionCache(GetCurrentProcess(), image + reads[2], 7);
    FlushInstructionCache(GetCurrentProcess(), image + reads[3], size);

    return true;
}

void onHudDeath(NLComponent* source)
{
    uint64_t owner = source->owner->globalID & ~serverOwner;
    if (owner != playerLayer::jesse && owner != playerLayer::guestJesse)
        callStateMethod(0x412A00, source);
    // Both placed players' death screens are driven on the client thread by slot.
}

template<size_t Method>
void updateStreamedClip(AnimationSource* source)
{
    // Central Executive replicates a timeline index before its local clips
    // have streamed. gameSetup applies the current index when they arrive.
    if ((unsigned)*source->clipIndex < source->clips.count)
        callCoreMethod(Method, source);
}

void bindAnimationPins()
{
    NLFlowNodeType* type = at<FlowType>(0xCE0350)(*(uint32_t*)(coreImage + 0x85D8AC));
    const struct { const char* name; size_t original; AnimationChanged replacement; } pins[] = {
        {"m_in_iAnimationIndex", 0xF9760, &updateStreamedClip<0xF9760>},
        {"m_in_fPlayTime", 0xF9700, &updateStreamedClip<0xF9700>}
    };
    for (const auto& entry : pins) {
        int index = at<PinByName>(0xCDF7A8)(type, entry.name);
        if (index >= 0) {
            AnimationPin* pin = (AnimationPin*)at<PinAt>(0xCDE478)(type, index);
            if (pin->changed == (AnimationChanged)(coreImage + entry.original))
                pin->changed = entry.replacement;
        }
    }
}

NLNamedMutex* createProfileMutex(NLNamedMutex* result, const NLLevelName*, bool owned)
{
    // Let one host and one guest run on the same PC.
    NLStartupOptions* options = at<NLStartupOptions*>(startupOptionsPtr);

    if (options) {
        if (forceWindowed) {
            options->forceWindowed = true;
            options->resizable = true;
        }
        options->skipToMenu = true;
        options->alwaysInFocus = true;
    }

    if (hosting)
        return namedMutex(result, "Control-CSRM-LH", owned);

    return namedMutex(result, "Control-CSRM-LJ", owned);
}

void resolveHighlightOwner(uint64_t* target, const uint64_t* owner)
{
    // Both placed Jesses have a HighlightComponent. Just before the client
    // reconnects its mesh pin, clear the remote Jesse's target on this view.
    if (_ReturnAddress() == image + 0x146841) {
        NLComponent* component = (NLComponent*)((Byte*)target - 64);
        uint64_t remote = hosting ? playerLayer::guestJesse : playerLayer::jesse;
        if (component->owner->globalID == (clientOwner | remote)) {
            *target = 0;
            return;
        }
    }
    copyOwnership(target, owner);
}

void tuneStairSweep(Byte* physics)
{
    // Keep stair prediction, but shorten its stock 2x sweep. At the Executive
    // ledge the longer sweep repeatedly pushes a blocked capsule sideways.
    *(float*)(physics + 0x1A0FC0) = 1.5f;
}

NLManagerMask networkedLayers(NLWorldFacade* facade, const NLManagerMask& enabled)
{
    // Manager indices can be reused after sector travel. Resolve the episode
    // at serialization time: a bit left by an old layer can otherwise enable
    // 114,488 Research scenery objects in a single reliable frame.
    NLManagerMask layers = enabled;

    for (unsigned id = 0; id < _countof(facade->managers); id++) {
        const uint64_t bit = 1ULL << (id % 64);
        NLStreamingManager* manager = facade->managers[id];

        if ((layers.bits[id / 64] & bit) && manager && manager->vtable == netImage + streamingManagerVtable &&
            (manager->streamingUnit & 0x3fff) == 0x88)
            layers.bits[id / 64] &= ~bit;
    }
    return layers;
}

bool appendPageControls(NLResourceHandler* handler, std::string& document, const char* path, const char* controls)
{
    NLPageResource** resources = (NLPageResource**)handler->pageResources.data;

    for (uint32_t i = 0; i < handler->pageResources.count; i++) {
        NLPageResource* resource = resources[i];
        NLPageResourceEntry* files = (NLPageResourceEntry*)resource->files.data;

        for (uint32_t j = 0; resource->data && j < resource->files.count; j++) {
            const NLPageResourceEntry& file = files[j];

            if (file.streamedID != UINT64_MAX || strcmp(file.path.string.text, path) != 0)
                continue;

            document.assign((const char*)(resource->data + file.offset), file.length);

            size_t end = document.rfind("</body>");

            if (end == std::string::npos)
                return false;

            document.insert(end, controls);

            return true;
        }
    }

    return false;
}

using namespace predictions;

namespace {
constexpr size_t solveCameraObstruction = 0x1F55E0;
constexpr size_t cameraPredictionRayReturn = 0x1F594A, scratchFreeSlot = 0xCE0C98;

typedef bool (*IsClient)(void*);
typedef int (*NetworkRole)(void*);
IsClient retailIsClient;
NetworkRole retailNetworkRole;
using CastFatRay = bool (*)(void*, float, const float*, const float*, const void*, void*);
CastFatRay castFatRay;
thread_local bool previewingCamera;

bool (*ownsPredictedComponent)(void*);

static void anticipateCameraObstruction(Byte* tail, const float* pivot, const float* rayEnd)
{
    const float* current = (const float*)(tail + 192);
    const float* previous = (const float*)(tail + 240);
    float drop = previous[1] - current[1];
    if (drop < 0.1f || drop > 0.5f)
        return;

    float arm[3], lengthSq = 0;
    for (unsigned i = 0; i < 3; i++) {
        arm[i] = rayEnd[i] - pivot[i];
        lengthSq += arm[i] * arm[i];
    }
    if (lengthSq < 0.01f)
        return;

    // Reuse both native sweeps, with a separate list so forecast hits
    // don't fade objects. The current boom still gets the final hard clamp.
    using Solve = void (*)(float*, const float*, float*, void*, NLVector*);
    float length = sqrtf(lengthSq);
    float deltaTime = *(float*)(*at<Byte**>(clientTimeSlot) + 72);
    float& fraction = *(float*)(tail + 528);
    float limit = fraction - deltaTime * 7.0f / length;
    float target = fraction;
    constexpr float ahead[] = {3.0f, 1.5f}; // 100 ms and 50 ms at 30 Hz
    for (float steps : ahead) {
        float nextPivot[3], nextEye[3];
        for (unsigned i = 0; i < 3; i++) {
            float shift = (current[i] - previous[i]) * steps;
            nextPivot[i] = pivot[i] + shift;
            // The native ray ends 0.2 units short of the desired eye.
            nextEye[i] = rayEnd[i] + shift + arm[i] * (0.2f / length);
        }

        NLVector hits{nullptr, 0, 0, 4};
        float predicted = 1;
        ((Solve)(image + solveCameraObstruction))(nextEye, nextPivot, &predicted, nullptr, &hits);
        if (hits.data && !(hits.flags & 2))
            at<void (*)(void*)>(scratchFreeSlot)(hits.data);
        target = fminf(target, predicted);

        // Check the nearer pose if the far probe can see past an edge
        // while the camera is still retracting.
        if (fraction >= 1 || target <= limit)
            break;
    }
    fraction = fminf(fraction, fmaxf(target, limit));
}

static bool castCameraRay(void* scene, float radius, const float* from, const float* to, const void* filter, void* hit)
{
    if (_ReturnAddress() == image + cameraPredictionRayReturn && !previewingCamera) {
        // This call is only made by the player rig's tail camera.
        previewingCamera = true;
        anticipateCameraObstruction((Byte*)at<NLPlayerCameraRig*>(playerCameraState)->tailCamera, from, to);
        previewingCamera = false;
    }
    return castFatRay(scene, radius, from, to, filter, hit);
}

static int dodgeTickRole(void* instance)
{
    int role = retailNetworkRole(instance);
    // Only the entry check. The next call in this tick selects the clock and
    // must keep the actual role so prediction advances on client fixed time.
    if (role == 1 && (Byte*)_ReturnAddress() == image + 0x6D5BF && ownsPredictedComponent(instance))
        return 2;
    return role;
}

static bool isAbilityReplica(void* instance)
{
    if (!retailIsClient(instance))
        return false;
    // Only the update and scheduling checks in the movement producers. Keep
    // client role for networking, damage, world entities and all other callers.
    switch ((Byte*)_ReturnAddress() - image) {
    case 0xCBA3F: // Levitate
    case 0xD14CF: case 0xD167D: // Melee
    case 0xE6924: case 0xE698B: case 0xE69C2:
    case 0xE6A1F: case 0xE6A9D: case 0xE6C4A: // Slam
    case 0xEEB6F: case 0xEEC83: // Sprint
        return !ownsPredictedComponent(instance);
    }
    return true;
}

}

static InterpolateBone retailInterpolateBone;
static thread_local bool suppressCameraBone;
static thread_local NLTransform* cameraBoneOutput;

using SetAnimationPrediction = void (*)(NLComponent*, bool);
using EnableParameterWriting = void (*)(void*, bool);
using GetParameterIndex = uint16_t (*)(const void*, uint32_t);
using GetFloatParameter = float (*)(const void*, uint16_t);
static EnableParameterWriting enableParameterWriting;
static GetParameterIndex getParameterIndex;
static GetFloatParameter getFloatParameter;
static uint32_t pendingAnimationAvatar;
constexpr size_t retailAnimationPrediction = 0x5475F5;

bool validateAnimationPrediction()
{
    HMODULE puppet = GetModuleHandleW(L"puppet_rmdwin7_f.dll");
    enableParameterWriting = (EnableParameterWriting)GetProcAddress(puppet,
        "?enableWriting@ControlParameters@puppet@@QEAAX_N@Z");
    getParameterIndex = (GetParameterIndex)GetProcAddress(puppet, "?getIndex@ControlParameters@puppet@@QEBAGI@Z");
    getFloatParameter = (GetFloatParameter)GetProcAddress(puppet, "?getFloat@ControlParameters@puppet@@QEBAMG@Z");
    return enableParameterWriting && getParameterIndex && getFloatParameter &&
           *(const Byte**)(coreImage + animationPredictionSlot) == coreImage + retailAnimationPrediction;
}

static bool usesDeathAnimation(const void* parameters)
{
    uint16_t index = getParameterIndex(parameters, 0x04ABD1ED); // animDamageAmount
    return index != UINT16_MAX && getFloatParameter(parameters, index) >= 1.0f;
}

void setLanAnimationPrediction(NLComponent* state, bool enabled)
{
    if (state->instance) {
        uint64_t id = state->owner->globalID;
        if (id == (clientOwner | playerLayer::jesse) || id == (clientOwner | playerLayer::guestJesse)) {
            uint32_t handle = state->owner->instanceHandle;
            void* parameters = *(void**)((Byte*)state->instance + 64);
            // Re-possession can precede the alive mixer frame. Let the native
            // replica update restore its graph state before predicting again.
            if (enabled && state->networkUpdateState == 2 && parameters && usesDeathAnimation(parameters)) {
                pendingAnimationAvatar = handle;
                return;
            }
            if (pendingAnimationAvatar == handle)
                pendingAnimationAvatar = 0;
            ((SetAnimationPrediction)(coreImage + retailAnimationPrediction))(state, enabled);
            if (parameters)
                enableParameterWriting(parameters, state->networkUpdateState == 1);
            return;
        }
    }
    ((SetAnimationPrediction)(coreImage + retailAnimationPrediction))(state, enabled);
}

void resumeLanAnimationPrediction(NLEntity* avatar)
{
    if (!avatar) {
        pendingAnimationAvatar = 0;
        return;
    }
    NLComponent* state = componentWithTable(avatar, coreImage + 0x5956F0);
    if (state && state->instance) {
        Byte* parameters = *(Byte**)((Byte*)state->instance + 64);
        if (!parameters)
            return;
        // Travel can allocate a new parameter block after possession has
        // already put the new mixer into local prediction.
        if (state->networkUpdateState == 1 && !parameters[32])
            enableParameterWriting(parameters, true);
        if (pendingAnimationAvatar == avatar->instanceHandle && !usesDeathAnimation(parameters))
            setLanAnimationPrediction(state, true);
    }
}

static void interpolateCameraBone(const void* storage, NLTransform* bone, unsigned index, float fraction)
{
    const void* caller = _ReturnAddress();
    const bool cameraBone = caller == image + 0x4B6CE3;
    const bool parentBone = caller == image + 0x4B6CF6;
    if (!cameraBone && !parentBone) {
        retailInterpolateBone(storage, bone, index, fraction);
        return;
    }

    if (cameraBone) {
        cameraBoneOutput = bone;
        suppressCameraBone = false;
        if (hosting && followedAvatar == (clientOwner | playerLayer::jesse)) {
            NLEntity* host = entityForID(serverOwner | playerLayer::jesse);
            const Byte* movement = host ? (const Byte*)componentWithTable(host, image + 0xD66B80) : nullptr;
            suppressCameraBone = movement && *(const int*)(movement + 576) != 4 && !movement[264];
        } else if (!hosting && followedAvatar == (clientOwner | playerLayer::guestJesse)) {
            suppressCameraBone = predictions::suppressLocomotionCameraBone();
        }
    }
    const NLTransform neutral{{0, 0, 0, 1}, {}};
    if (!suppressCameraBone) {
        retailInterpolateBone(storage, bone, index, fraction);
        if (validRotation(bone->rotation) && validPosition(bone->position))
            return;

        // The native camera consumes both samples after the parent call.
        // An invalid pose would leave it stuck on the last valid eye transform.
        if (parentBone)
            *cameraBoneOutput = neutral;
        suppressCameraBone = true;
    }
    *bone = neutral;
}

void installCameraBoneOverride(InterpolateBone interpolate)
{
    retailInterpolateBone = interpolate;
    at<InterpolateBone>(interpolateBoneSlot) = &interpolateCameraBone;
}

void renderWithCameraOverride(CorrectedRender render, NLInGameState* state,
                              const uint32_t* action, void (*update)(NLInGameState*, const uint32_t*),
                              NLPlayerCameraRig* camera, float deltaTime)
{
    NLPlayerStatus* status = nullptr;
    int savedMode = 0;
    if (!hosting) {
        AcquireSRWLockShared(&frameLock);
        const uint8_t mode = clientGameplay.cameraMode;
        ReleaseSRWLockShared(&frameLock);

        if (mode && mode <= 5) {
            if (NLEntity* avatar = entityForID(followedAvatar))
                status = (NLPlayerStatus*)componentWithTable(avatar, image + 0xD72EF0);
            if (status) {
                savedMode = status->publishedMode;
                status->publishedMode = mode - 1;
            }
        }
    }

    render(state, action, update, camera, deltaTime);
    if (status)
        status->publishedMode = savedMode;
}

void installPredictionWorkarounds(bool (*ownsComponent)(void*))
{
    ownsPredictedComponent = ownsComponent;
    for (size_t role : abilitySetupRoles)
        image[role + 3] = 4;
    retailIsClient = at<IsClient>(isClientSlot);
    retailNetworkRole = at<NetworkRole>(networkRoleSlot);
    at<NetworkRole>(networkRoleSlot) = &dodgeTickRole;
    at<IsClient>(isClientSlot) = &isAbilityReplica;
    // Let Jump advance on the owning client's ordinary fixed tick, too.
    image[jumpUpdateBranch + 1] = 0;
    FlushInstructionCache(GetCurrentProcess(), image + abilityStart, abilityBytes);

    castFatRay = at<CastFatRay>(castFatRaySlot);
    at<CastFatRay>(castFatRaySlot) = &castCameraRay;
}

void finishLanAIJobs(NLBonsaiManager* manager, float deltaTime)
{
    // The single-player server waits for this job before its next simulation
    // step. The multiplayer step omits the wait, so every pre-physics update
    // overwrites a live job handle until the 1024-entry pool is exhausted.
    updateEndOfFrame(manager, deltaTime);
    waitForAIJobs(manager);
}

void keepLanLoadoutResponsive(NLInGameState* inGame)
{
    // Loadout can open synchronously inside the native tick. Cancel its
    // single-player pause request before that same tick consumes it.
    if (inGame->gameplayMenuOpen && inGame->pauseRequested && inGame->state.client->session->parameters.kind > 1)
        inGame->pauseRequested = false;
}

void signalGuestEpisodeReady(NLLoadingState* state)
{
    if (hosting || !loadingLanWorld || at<Byte>(serverStreamingReady))
        return;
    const NLClientSession* session = gameSession(state->state.client);
    if (session && avatarSelectionFinished(session)) {
        // The native readiness flag is process-local. Its avatar-selection
        // reply is visible to the guest; the loader still checks local jobs.
        at<Byte>(serverStreamingReady) = 1;
        logMessage("Host finished level setup; continuing guest episode streaming.");
    }
}

void restartPlacedEncounter(NLEntity* entity, NLPreplacedEncounter* encounter, NLEncounterSpawner* spawner)
{
    if (entity->hideReasons & 4)
        callCoreMethod(0x126CE0, entity, false, 4u, false);
    // A non-reusable campaign encounter refuses activate() after a clear.
    encounter->completed = false;
    callStateMethod(0x2D0040, spawner, -1);
}

void revealEncounterCharacters(const NLVector& characters)
{
    const auto* refs = (const NLEncounterCharacterRef*)characters.data;
    for (uint32_t i = 0; i < characters.count; i++) {
        NLEntity* actor = entityForID(serverOwner | refs[i].id);
        if (actor && (actor->hideReasons & 4))
            callCoreMethod(0x126CE0, actor, false, 4u, false);
    }
}

static Byte* allocateNearCode(size_t callSite)
{
    SYSTEM_INFO system;
    GetSystemInfo(&system);
    uintptr_t mask = system.dwAllocationGranularity - 1;
    uintptr_t limit = (uintptr_t)(image + callSite + 5) + INT32_MAX;
    for (uintptr_t candidate = (uintptr_t)image + 0x12A0000; candidate < limit;) {
        MEMORY_BASIC_INFORMATION region;
        if (!VirtualQuery((void*)candidate, &region, sizeof(region)))
            break;
        uintptr_t end = (uintptr_t)region.BaseAddress + region.RegionSize;
        uintptr_t aligned = (candidate + mask) & ~mask;
        if (region.State == MEM_FREE && aligned < limit && aligned + system.dwPageSize <= end) {
            Byte* thunk = (Byte*)VirtualAlloc((void*)aligned, system.dwPageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            if (thunk)
                return thunk;
        }
        candidate = end;
    }
    return nullptr;
}

static bool protectCode(Byte* code, size_t size)
{
    DWORD old;
    if (!VirtualProtect(code, size, PAGE_EXECUTE_READ, &old)) {
        VirtualFree(code, 0, MEM_RELEASE);
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), code, size);
    return true;
}

static bool callsEntry(size_t call, size_t entry)
{
    int32_t displacement;
    memcpy(&displacement, image + call + 1, sizeof(displacement));
    return image[call] == 0xE8 && call + 5 + displacement == entry;
}

static void* makeCallThunk(size_t call, const void* replacement)
{
    Byte* thunk = allocateNearCode(call);
    if (!thunk)
        return nullptr;
    Byte jump[] = {0xFF, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}; // jmp [rip], then address
    memcpy(jump + 6, &replacement, sizeof(replacement));
    memcpy(thunk, jump, sizeof(jump));
    return protectCode(thunk, sizeof(jump)) ? thunk : nullptr;
}

static void redirectCall(size_t call, const void* thunk)
{
    int32_t displacement = (int32_t)((const Byte*)thunk - (image + call + 5));
    memcpy(image + call + 1, &displacement, sizeof(displacement));
    FlushInstructionCache(GetCurrentProcess(), image + call, 5);
}

static void queueServerExplosion(void* system, const Byte* request)
{
    const uint32_t source = *(const uint32_t*)(request + 4);
    if (source && !(source & 0x80000000u)) {
        using Lookup = NLEntity* (*)(void*, uint32_t);
        NLEntity* actor = at<Lookup>(0xCE0CA0)(at<void**>(0xCE0CB8)[0], source);
        // A listen host can evaluate the impact in both worlds. The stock
        // self-hit filter compares entity pointers, so it only finds the
        // caster when the source belongs to the authoritative world.
        if (actor && avatarSlot(actor->globalID | serverOwner) >= 0)
            return;
    }

    callStateMethod(0x3D5DA0, system, request);
}

bool installServerExplosionOwner()
{
    constexpr size_t calls[] = {0x177418, 0x0E4353}; // shared explosion queue and Slam's inline path
    for (size_t call : calls)
        if (!callsEntry(call, 0x3D5DA0))
            return false;
    WritableRegion shared(calls[0], 5, image, PAGE_EXECUTE_READWRITE);
    WritableRegion slam(calls[1], 5, image, PAGE_EXECUTE_READWRITE);
    if (!shared.writable || !slam.writable)
        return false;
    const void* thunk = makeCallThunk(calls[1], (const void*)&queueServerExplosion);
    if (!thunk)
        return false;
    for (size_t call : calls)
        redirectCall(call, thunk);
    return true;
}

using SceneGetter = void* (*)();
static SceneGetter getServerScene;

static void* meleeImpactScene()
{
    if (_ReturnAddress() == image + 0x0D059E)
        return at<SceneGetter>(0xCDD218)();
    return getServerScene();
}

static void queueMeleeExplosion(const Byte* request)
{
    // The local animation's ground query and effects run on the guest.
    // Only the native server-side cast may submit the gameplay blast.
    if (*(const uint32_t*)(request + 4) & 0x80000000u)
        callStateMethod(0x1773A0, request);
    else
        previewMeleeImpulse(request);
}

static uintptr_t createMeleePointLight(void* lights, uint32_t name, NLEntity* owner, float fadeIn,
                                     float duration, float fadeOut, float intensity, const float* color,
                                     float radius, float range, bool flag, bool attach, int bone,
                                     const void* transform, bool effect)
{
    if (name == meleeLightName && owner->globalID == followedAvatar && !intensity) {
        AcquireSRWLockShared(&frameLock);
        const float sample = clientGameplay.meleeLightIntensity;
        const bool available = receivedGameplay && GetTickCount64() - receivedAt < 500;
        ReleaseSRWLockShared(&frameLock);
        if (available && isfinite(sample) && sample > 0) {
            // The authored client event runs locally, but its intensity
            // lookup explicitly reads the server's global-variable system.
            intensity = sample;
            markPredictedMeleeLight();
        }
    }
    return ((decltype(&createMeleePointLight))(image + 0x371270))(
        lights, name, owner, fadeIn, duration, fadeOut, intensity, color, radius, range, flag, attach, bone, transform, effect);
}

bool installGuestMeleeImpact()
{
    constexpr size_t queue = 0x0D042F, scene = 0xCDCDD0, light = 0x13E5ED;
    if (!callsEntry(queue, 0x1773A0) || !callsEntry(light, 0x371270))
        return false;
    WritableRegion call(queue, 5, image, PAGE_EXECUTE_READWRITE);
    WritableRegion getter(scene, sizeof(SceneGetter));
    WritableRegion lightCall(light, 5, image, PAGE_EXECUTE_READWRITE);
    if (!call.writable || !getter.writable || !lightCall.writable)
        return false;
    const void* thunk = makeCallThunk(queue, (const void*)&queueMeleeExplosion);
    const void* lightThunk = makeCallThunk(light, (const void*)&createMeleePointLight);
    if (!thunk || !lightThunk)
        return false;
    getServerScene = at<SceneGetter>(scene);
    at<SceneGetter>(scene) = &meleeImpactScene;
    redirectCall(queue, thunk);
    redirectCall(light, lightThunk);
    return true;
}

static float* launchFallbackTarget(NLLaunchObject* object, float* target)
{
    using Fallback = float* (*)(uintptr_t, float*);
    NLEntity* caster = serverEntity(object->playerHandle);
    if (caster && caster->globalID == (serverOwner | playerLayer::guestJesse) && serverEntity(object->rigidBodyHandle)) {
        const auto* selector = (const NLTargetSelector*)componentWithTable(caster, image + 0xD82698);
        if (selector && validRotation(selector->camera.rotation) && validPosition(selector->camera.position)) {
            // Use the native camera solve without its immediate retarget pass,
            // which can re-enter this same fallback for a non-primary caster.
            using SolveAim = float* (*)(NLLaunchObject*, float*, const NLTransform*, bool);
            return ((SolveAim)(image + 0x0C3C60))(object, target, &selector->camera, false);
        }
    }
    return ((Fallback)(image + 0x0C3B00))(0, target);
}

bool installGuestLaunchAim()
{
    constexpr size_t call = 0x0C3AA9;
    constexpr Byte original[] = {0xE8, 0x52, 0, 0, 0};
    if (memcmp(image + call, original, sizeof(original)) != 0)
        return false;
    WritableRegion entry(call, sizeof(original), image, PAGE_EXECUTE_READWRITE);
    if (!entry.writable)
        return false;
    Byte* thunk = allocateNearCode(call);
    if (!thunk)
        return false;

    // The stock fallback only uses RDX (the output); RDI holds the Launch object.
    Byte jump[] = {
        0x48, 0x8B, 0xCF,                               // mov rcx, rdi
        0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0 // mov rax, address; jmp rax
    };
    auto replacement = &launchFallbackTarget;
    memcpy(jump + 5, &replacement, sizeof(replacement));
    memcpy(thunk, jump, sizeof(jump));
    if (!protectCode(thunk, sizeof(jump)))
        return false;

    int32_t displacement = (int32_t)((intptr_t)thunk - (intptr_t)(image + call + sizeof(original)));
    memcpy(image + call + 1, &displacement, sizeof(displacement));
    FlushInstructionCache(GetCurrentProcess(), image + call, sizeof(original));
    return true;
}

bool installReplayInputCopy(NLCharacterInputFrame* (*replacement)(NLCharacterInputFrame*, const NLCharacterInputFrame*))
{
    constexpr size_t collectInputCopy = 0x24D049;
    constexpr Byte original[] = {
        0xE8, 0x62, 0, 0, 0, 0x89, 0xBB, 0xE4, 3, 0, 0,
        0x48, 0x39, 0x8B, 0x58, 8, 0, 0, 0x74, 0x23, 0x48, 0x89, 0x8B, 0x58, 8, 0, 0
    };
    if (memcmp(image + collectInputCopy, original, sizeof(original)) != 0)
        return false;

    WritableRegion copy(collectInputCopy, sizeof(original), image, PAGE_EXECUTE_READWRITE);
    if (!copy.writable)
        return false;

    // The sample is copied before it is published to the guest's gameplay pins.
    // Keep that native CALL and give it a reachable jump to the plugin.
    Byte* thunk = allocateNearCode(collectInputCopy);
    if (!thunk)
        return false;

    Byte jump[] = {0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0}; // mov rax, address; jmp rax
    uintptr_t target = (uintptr_t)replacement;
    memcpy(jump + 2, &target, sizeof(target));
    memcpy(thunk, jump, sizeof(jump));
    if (!protectCode(thunk, sizeof(jump)))
        return false;

    int32_t displacement = (int32_t)((intptr_t)thunk - (intptr_t)(image + collectInputCopy + 5));
    memcpy(image + collectInputCopy + 1, &displacement, sizeof(displacement));
    // The local native copy leaves the input in RCX. Use the wrapper's ABI return in RAX.
    image[collectInputCopy + 13] = image[collectInputCopy + 22] = 0x83;
    FlushInstructionCache(GetCurrentProcess(), image + collectInputCopy, sizeof(original));
    return true;
}
}
