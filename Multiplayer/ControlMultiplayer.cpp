// Native LAN gameplay and level loading for Control DX11 0.0.269.9979.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>

#include <atomic>
#include <stdio.h>
#include <string.h>

#include "MultiplayerInternal.h"
#include "Hacks.h"
#include "PhysXSceneFlags.h"

namespace lan {

constexpr size_t saveSlotFormat = 0xD20EE0;
constexpr size_t loadStreamingFrameSlot = streamingManagerVtable + 0xF0;
constexpr size_t buildDeltaSlot = 0xCDCC28, applyDeltaSlot = 0xCDCB00;
constexpr size_t openArchiveSlot = 0xCDF288, selectAvatarsSlot = 0xCDBBD8;
constexpr size_t presentSlot = 0xCDD718;
constexpr size_t instanceMutexSlot = 0xCDF588;
constexpr size_t enableManagerSlot = 0xCDCBD8, serverActionSlot = 0xCDB078;
constexpr size_t reconcileSlot = multiplayerClientVtable + 288;
constexpr size_t networkClientConnectSlot = 0xCDCB40, networkServerStartSlot = 0xCDCC50;
constexpr size_t worldBaselineSlot = 0xCDCAC0, managerReadySlot = 0xCDCAF0;
constexpr size_t aiEndFrameSlot = 0xCDAC08, aiWaitSlot = 0xCDAC10;
static InterpolateBone interpolateBone;

Byte* image;
Byte* coreImage;
Byte* uiImage;
Byte* netImage;
Byte* physicsImage;
bool forceWindowed;
Mutex originalMutex;
NamedMutex namedMutex;
int (*rpcCallerIndex)(const void* context);
std::atomic_uint loadedPlayers{0};
ServerAction sendServerAction;
ClientAction sendClientAction;
bool (*serverRunning)(const NLGameServer* server);
AIFrame updateEndOfFrame;
void (*waitForAIJobs)(NLBonsaiManager* manager);
WorldBaseline createWorldBaseline;
EnableManager enableManager;
void (*sendManagerReady)(NLNetworkClient* client, Byte manager);
BuildDelta buildDelta;
ApplyDelta applyDelta;
LoadStreamingFrame loadStreamingFrame;
OpenArchive openArchive;
void* (*allocateGameMemory)(size_t size, size_t alignment);
NLBufferedMemoryFile* (*makeMemoryFile)(NLBufferedMemoryFile* file, const char* bytes, size_t size);
NLGlobalIDMap* (*globalIDMap)();
void* (*findObject)(const NLGlobalIDMap* map, const uint64_t* id);
bool (*avatarSelectionFinished)(const NLClientSession* session);
NLClientController* (*playerController)(NLClientSession* session);
NLEntity* (*avatarObject)(NLClientController* controller);
void (*copyOwnership)(uint64_t*, const uint64_t*);
NLServerController* (*serverController)(NLServerSession* session, int slot);
int (*serverPlayerCount)(const NLServerSession* session);
void (*bindAvatar)(NLServerController* controller, const uint32_t* instanceHandle);
void (*selectAvatars)(NLServerSession* session);
uint64_t spawnedEnemies[enemyLimit];
EnemyModels lastModels;
uint32_t displayRoots[enemyLimit];
void (*initializePhysics)();
void (*updateRenderOutputPins)(NLDynamicCollision*);
BreakEvents syncBreakEvents;
size_t (*bodyCount)(const NLCollisionPackage*);
uint16_t (*getBodyLayer)(const NLCollisionPackage*, int);
void (*setBodyLayer)(NLCollisionPackage*, int, uint16_t);
bool (*getBodyGravity)(const NLCollisionPackage*, int);
void (*setBodyGravity)(NLCollisionPackage*, int, bool);
NLTransform* (*getPivot)(const NLCollisionPackage*, NLTransform* result, int body);
NLTransform* (*getPackageRoot)(const NLCollisionPackage*, NLTransform* result, float fraction);
void (*setPivot)(NLCollisionPackage*, int body, const NLTransform* pose);
Teleport teleport;
void (*setPreviousWorldTransform)(NLTransformComponent*, const NLTransform*);
void (*setWorldTransform)(NLTransformComponent*, const NLTransform*);
void* (*clientSpawner)(int role);
void (*spawnProp)(void* spawner, const uint64_t* entityID, const uint64_t* archetype);
void (*despawnProp)(void* spawner, const uint64_t* entityID);
void (*setItemHolder)(NLItemState*, uint32_t);
void (*equipItem)(NLItemState*);
void* (*streamedResourceType)(const void*);
bool (*readyResource)(const void*);
bool (*instantiated)(const NLEntity*);
LoadEpisode serverLoadEpisode, clientLoadEpisode;

bool pointsToEntry(size_t slot, size_t entry)
{
    return at<const Byte*>(slot) == image + entry;
}

template<typename T>
T exported(HMODULE module, const char* name)
{
    return (T)GetProcAddress(module, name);
}

bool matchesBuild(HMODULE module, DWORD timestamp, DWORD size)
{
    if (!module)
        return false;

    const Byte* base = (const Byte*)module;
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)base;
    const IMAGE_NT_HEADERS64* pe = (const IMAGE_NT_HEADERS64*)(base + dos->e_lfanew);

    return pe->FileHeader.TimeDateStamp == timestamp && pe->OptionalHeader.SizeOfImage == size;
}

bool install()
{
    using namespace controlPhysics;
    // Both roles read Control's real preferences. Only campaign save slots
    // need separate names: LAN autosaves must not replace a solo checkpoint.
    constexpr char stockSlot[] = "savegame-slot-%02d";
    constexpr char hostSlot[sizeof(stockSlot)] = "csrm-host-%02d";
    constexpr char joinSlot[sizeof(stockSlot)] = "csrm-join-%02d";
    constexpr Byte skipClientJump[] = {0x48, 0x83, 0xF8, 2, 0x0F, 0x84};
    Byte* sceneFlags = physicsImage + rigidSceneFlags;
    const bool patchSceneFlags = memcmp(sceneFlags, enhancedRigidSceneFlags, sizeof(enhancedRigidSceneFlags)) != 0;
    for (size_t role : predictions::abilitySetupRoles)
        if (memcmp(image + role, skipClientJump, sizeof(skipClientJump)) != 0)
            return false;

    if (!lobby::validateHooks() || at<OpenArchive>(openArchiveSlot) != openArchive || at<decltype(selectAvatars)>(selectAvatarsSlot) != selectAvatars ||
        memcmp(image + predictions::clientInputLengthBranch, predictions::skipInputLength, sizeof(predictions::skipInputLength)) != 0 ||
        at<uint16_t>(predictions::jumpUpdateBranch) != 0x7A75 || at<void*>(predictions::movementAnimationSetupSlot) != image + 0x31B230 ||
        at<Teleport>(teleportSlot) != teleport || at<InterpolateBone>(interpolateBoneSlot) != interpolateBone ||
        at<AIFrame>(aiEndFrameSlot) != updateEndOfFrame || at<decltype(waitForAIJobs)>(aiWaitSlot) != waitForAIJobs ||
        at<WorldBaseline>(worldBaselineSlot) != createWorldBaseline ||
        at<decltype(sendManagerReady)>(managerReadySlot) != sendManagerReady ||
        at<ClientAction>(clientActionSlot) != sendClientAction ||
        !pointsToEntry(developerModeSlot, developerMode) || !pointsToEntry(outfitInitSlot, outfitInit) ||
        memcmp(image + saveSlotFormat, stockSlot, sizeof(stockSlot)) != 0 ||
        at<Mutex>(instanceMutexSlot) != originalMutex || (frameTicks && at<decltype(present)>(presentSlot) != present) ||
        at<decltype(copyOwnership)>(0xCDE7F0) != copyOwnership ||
        !pointsToEntry(multiplayerClientVtable + 256, 0x431E50) ||
        !pointsToEntry(reconcileSlot, predictions::restoreAndReplay) ||
        at<EnableManager>(enableManagerSlot) != enableManager || at<decltype(initializePhysics)>(0xCDD0E0) != initializePhysics ||
        (patchSceneFlags && memcmp(sceneFlags, stockRigidSceneFlags, sizeof(stockRigidSceneFlags)) != 0) ||
        at<BreakEvents>(0xCDBC88) != syncBreakEvents || *(decltype(rpcCallerIndex)*)(coreImage + 0x58C6A0) != rpcCallerIndex ||
        at<ServerAction>(serverActionSlot) != sendServerAction ||
        at<decltype(clearString)>(0xCDE420) != clearString ||
        !pointsToEntry(soundUpdateSlot, soundUpdate) || !pointsToEntry(serverQueueInputSlot, serverQueueInput) || !pointsToEntry(serverReadInputSlot, serverReadInput) ||
        !pointsToEntry(hudUpdateSlot, hudUpdate) || !pointsToEntry(hudBindSlot, hudBind) || !pointsToEntry(setupTimelineSlot, setupTimeline) ||
        at<BuildDelta>(buildDeltaSlot) != buildDelta || at<ApplyDelta>(applyDeltaSlot) != applyDelta ||
        *(LoadStreamingFrame*)(netImage + loadStreamingFrameSlot) != loadStreamingFrame ||
        *(LoadPredictedFrame*)(netImage + loadStreamingFrameSlot + 8) != (LoadPredictedFrame)(netImage + 0x3FC50) ||
        !pointsToEntry(serverLoadingEnterSlot, serverLoadingEnter) || !pointsToEntry(serverLoadingTickSlot, serverLoadingTick) ||
        !pointsToEntry(loadingEnterSlot, loadingEnter) || !pointsToEntry(loadingTickSlot, loadingTick) ||
        !pointsToEntry(inGameEnterSlot, inGameEnter) || !pointsToEntry(inGameTickSlot, inGameTick) || !pointsToEntry(inGameActionSlot, inGameAction) ||
        !pointsToEntry(pauseTickSlot, pauseTick) || !pointsToEntry(pauseActionSlot, connectionLostAction))
        return false;

    // XInput loads plugins on the startup thread before these states exist.
    // Obtain every writable region before changing the first one. The menu
    // and lobby vtables share one read-only page in this version.
    WritableRegion states(inGameTickSlot, lobby::menuLeaveSlot - inGameTickSlot + sizeof(void*));
    WritableRegion serverLoad(serverLoadingTickSlot, serverLoadingEnterSlot - serverLoadingTickSlot + sizeof(&enterServerLoading));
    WritableRegion pause(pauseTickSlot, pauseActionSlot - pauseTickSlot + sizeof(PauseAction));

    WritableRegion mutex(instanceMutexSlot, sizeof(Mutex));
    WritableRegion renderer(presentSlot, sizeof(present));
    WritableRegion highlight(0xCDE7F0, sizeof(copyOwnership));
    WritableRegion messages(multiplayerClientVtable + 256, reconcileSlot - (multiplayerClientVtable + 256) + sizeof(void*));
    WritableRegion subscriptions(enableManagerSlot, sizeof(EnableManager));
    WritableRegion breaks(0xCDBC88, sizeof(BreakEvents));
    WritableRegion caller(0x58C6A0, sizeof(rpcCallerIndex), coreImage);
    WritableRegion ai(aiEndFrameSlot, sizeof(AIFrame));
    WritableRegion physicsInit(0xCDD0E0, sizeof(initializePhysics));
    WritableRegion rigidScene(rigidSceneFlags, sizeof(stockRigidSceneFlags), physicsImage, PAGE_EXECUTE_READWRITE);
    WritableRegion cameraRay(predictions::castFatRaySlot, sizeof(void*));
    WritableRegion cameraBone(interpolateBoneSlot, sizeof(InterpolateBone));
    WritableRegion baseline(worldBaselineSlot, sizeof(WorldBaseline));
    WritableRegion focus(clientActionSlot, sizeof(ClientAction));
    WritableRegion backgroundWindow(developerModeSlot, sizeof(GameCondition));

    WritableRegion outfit(outfitInitSlot, sizeof(&initializeGuestOutfit));
    WritableRegion actions(serverActionSlot, sizeof(ServerAction));
    WritableRegion loading(lobby::loadingParametersSlot, sizeof(void*));
    WritableRegion episodeName(0xCDE420, sizeof(clearString));
    WritableRegion sound(soundUpdateSlot, sizeof(&updateGuestSound));

    WritableRegion pageLoader(lobby::loadPageSlot, sizeof(void*));
    WritableRegion pageBindings(lobby::bindEventSlot, sizeof(void*));
    WritableRegion creation(lobby::creationResultSlot, sizeof(void*));
    WritableRegion resources(lobby::readResourceSlot, sizeof(void*), uiImage);

    WritableRegion slots(saveSlotFormat, sizeof(stockSlot));
    WritableRegion page(lobby::lobbyPagePath, sizeof(lobby::missingPage));

    WritableRegion archives(openArchiveSlot, sizeof(OpenArchive));
    WritableRegion avatars(selectAvatarsSlot, sizeof(selectAvatars));
    WritableRegion placement(teleportSlot, sizeof(Teleport));
    WritableRegion input(serverQueueInputSlot, serverReadInputSlot - serverQueueInputSlot + sizeof(&readServerInput));
    WritableRegion animationSetup(predictions::movementAnimationSetupSlot, sizeof(void*));
    WritableRegion abilityRole(predictions::networkRoleSlot, predictions::isClientSlot + sizeof(void*) - predictions::networkRoleSlot);
    WritableRegion inputLength(predictions::clientInputLengthBranch, sizeof(predictions::skipInputLength), image, PAGE_EXECUTE_READWRITE);
    WritableRegion jumpSetup(predictions::abilityStart, predictions::abilityBytes, image, PAGE_EXECUTE_READWRITE);
    WritableRegion timeline(setupTimelineSlot, sizeof(&setupLanTimeline));
    WritableRegion hudMethods(hudUpdateSlot, sizeof(&updateGuestHud));

    WritableRegion layerFrames(loadStreamingFrameSlot, sizeof(loadStreamingFrame) + sizeof(LoadPredictedFrame), netImage);
    WritableRegion createDelta(buildDeltaSlot, sizeof(BuildDelta));
    WritableRegion readDelta(applyDeltaSlot, sizeof(ApplyDelta));

    if (!abilityRole.writable || !states.writable || !serverLoad.writable || !pause.writable || !mutex.writable || !subscriptions.writable || !actions.writable || !loading.writable ||
        !episodeName.writable || !physicsInit.writable || !rigidScene.writable || !cameraRay.writable || !cameraBone.writable || !sound.writable ||
        !pageLoader.writable || !pageBindings.writable || !resources.writable || !creation.writable ||
        !slots.writable || !page.writable || !highlight.writable || !messages.writable || (frameTicks && !renderer.writable) || !breaks.writable || !caller.writable ||
        !ai.writable || !baseline.writable || !focus.writable || !backgroundWindow.writable || !outfit.writable ||
        !archives.writable || !avatars.writable || !placement.writable ||
        !input.writable || !animationSetup.writable || !inputLength.writable || !jumpSetup.writable || !timeline.writable || !hudMethods.writable || !layerFrames.writable || !createDelta.writable || !readDelta.writable)
        return false;

    const size_t latencySlot = hosting ? networkServerStartSlot : networkClientConnectSlot;
    if (latencyMs && at<void*>(latencySlot) != netImage + (hosting ? networkServerStart : networkClientConnect))
        return false;
    WritableRegion latency(latencySlot, sizeof(void*));
    if (latencyMs && !latency.writable)
        return false;

    if (!hosting && !useLocalPresentationCharacter())
        return false;

    if (latencyMs) {
        if (hosting)
            at<decltype(&startDelayedServer)>(latencySlot) = &startDelayedServer;
        else
            at<decltype(&connectDelayedClient)>(latencySlot) = &connectDelayedClient;
    }

    if (hosting)
        memcpy(image + saveSlotFormat, hostSlot, sizeof(stockSlot));
    else
        memcpy(image + saveSlotFormat, joinSlot, sizeof(stockSlot));

    predictions::installHooks(image, netImage, reconcileSlot, loadStreamingFrameSlot + 8);
    installCameraStateReplication(interpolateBone);
    at<Mutex>(instanceMutexSlot) = &createProfileMutex;
    if (patchSceneFlags) {
        memcpy(sceneFlags, enhancedRigidSceneFlags, sizeof(enhancedRigidSceneFlags));
        FlushInstructionCache(GetCurrentProcess(), sceneFlags, sizeof(enhancedRigidSceneFlags));
    }
    at<decltype(initializePhysics)>(0xCDD0E0) = &initializeLanPhysics;
    at<decltype(copyOwnership)>(0xCDE7F0) = &resolveHighlightOwner;
    at<decltype(&queueClientMessage)>(multiplayerClientVtable + 256) = &queueClientMessage;
    if (frameTicks)
        at<decltype(present)>(presentSlot) = &presentCappedFrame;

    if (hosting) {
        *(decltype(rpcCallerIndex)*)(coreImage + 0x58C6A0) = &identifyLoadingPlayer;
        at<BreakEvents>(0xCDBC88) = &rememberBreak;
        at<decltype(&updateServerLoading)>(serverLoadingTickSlot) = &updateServerLoading;
        at<decltype(&enterServerLoading)>(serverLoadingEnterSlot) = &enterServerLoading;
        at<decltype(&setupLanTimeline)>(setupTimelineSlot) = &setupLanTimeline;
        at<decltype(&readServerInput)>(serverReadInputSlot) = &readServerInput;
        at<decltype(&queueServerInput)>(serverQueueInputSlot) = &queueServerInput;
        at<BuildDelta>(buildDeltaSlot) = &buildGameplayDelta;
        at<decltype(selectAvatars)>(selectAvatarsSlot) = &selectPlayerAvatars;
        at<GameCondition>(developerModeSlot) = &allowBackgroundWindow;
        at<AIFrame>(aiEndFrameSlot) = &finishServerAIFrame;
        at<EnableManager>(enableManagerSlot) = &enableLevelManager;
    }

    if (!hosting) {
        at<decltype(&updateGuestHud)>(hudUpdateSlot) = &updateGuestHud;
        at<decltype(&initializeGuestOutfit)>(outfitInitSlot) = &initializeGuestOutfit;
        at<WorldBaseline>(worldBaselineSlot) = &createGuestWorldBaseline;
        at<ServerAction>(serverActionSlot) = &dispatchServerAction;
        at<decltype(&updateGuestSound)>(soundUpdateSlot) = &updateGuestSound;
    }

    at<ApplyDelta>(applyDeltaSlot) = &applyGameplayDelta;
    *(LoadStreamingFrame*)(netImage + loadStreamingFrameSlot) = &loadPlayerLayerFrame;
    at<decltype(&updateLanInGame)>(inGameTickSlot) = &updateLanInGame;
    at<decltype(&handleInGameAction)>(inGameActionSlot) = &handleInGameAction;

    at<OpenArchive>(openArchiveSlot) = &openPlayerLayer;
    at<Teleport>(teleportSlot) = &placeAtJumpPoint;
    at<ClientAction>(clientActionSlot) = &dispatchClientAction;

    at<decltype(clearString)>(0xCDE420) = &clearEpisodeName;

    at<PauseAction>(pauseActionSlot) = &handlePauseAction;
    at<decltype(&updateMultiplayerPause)>(pauseTickSlot) = &updateMultiplayerPause;

    at<decltype(&updateLoading)>(loadingTickSlot) = &updateLoading;
    at<decltype(&enterLoading)>(loadingEnterSlot) = &enterLoading;
    at<decltype(&enterInGame)>(inGameEnterSlot) = &enterInGame;

    lobby::installHooks(resetGameplayForMenu, bindPresentationPins, bindPlayerPins);

    inputReplayAvailable = installInputReplay();
    if (!inputReplayAvailable)
        logMessage("Input replay hooks are unavailable on this build.");
    return true;
}

void initialize(HMODULE plugin)
{
    HMODULE exe = GetModuleHandleW(nullptr);

    if (exe != GetModuleHandleW(L"Control_DX11.exe"))
        return;

    int count;
    wchar_t** args = CommandLineToArgvW(GetCommandLineW(), &count);
    double fps = 0;
    bool lan = args && lobby::readLaunchArguments(count, args, fps, forceWindowed, latencyMs);

    LocalFree(args);

    if (!lan)
        return;

    HMODULE core = GetModuleHandleW(L"coregame_rmdwin7_f.dll");
    HMODULE net = GetModuleHandleW(L"network_rmdwin7_f.dll");
    HMODULE rl = GetModuleHandleW(L"rl_rmdwin7_f.dll");
    HMODULE ui = GetModuleHandleW(L"ui_rmdwin7_f.dll");
    HMODULE bonsai = GetModuleHandleW(L"bonsai_rmdwin7_f.dll");
    HMODULE physics = GetModuleHandleW(L"physics_rmdwin7_f.dll");

    if (!matchesBuild(exe, 0x5D63A177, 0x12A0000) || !matchesBuild(core, 0x5D63A089, 0x8E1000) ||
        !matchesBuild(net, 0x5D63A02F, 0xF0000) || !matchesBuild(rl, 0x5D639FB7, 0x3D4000) ||
        !matchesBuild(ui, 0x5D63A038, 0x154000) || !matchesBuild(physics, 0x5D63A01A, 0x1BA000)) {
        logMessage("Unsupported Control build.");
        return;
    }

    image = (Byte*)exe;
    coreImage = (Byte*)core;
    uiImage = (Byte*)ui;
    netImage = (Byte*)net;
    loadStreamingFrame = (LoadStreamingFrame)(netImage + 0x3FCD0);
    physicsImage = (Byte*)physics;

    initializePhysics = exported<decltype(initializePhysics)>(physics, "?init@physics@@YAXXZ");
    interpolateBone = exported<InterpolateBone>(GetModuleHandleW(L"puppet_rmdwin7_f.dll"),
        "?interpolateBone@BoneStorage@puppet@@QEBAXAEAVSIMDTransform@m@@IM@Z");
    rpcCallerIndex = exported<decltype(rpcCallerIndex)>(net, "?getCallerIndex@RPCContext@net@@QEBAHXZ");
    streamedResourceType = exported<decltype(streamedResourceType)>(rl, "?getResourceType@StreamedBase@r@@QEBAPEAVClassTypeInfo@2@XZ");
    readyResource = exported<decltype(readyResource)>(rl, "?isReady@Resource@r@@QEBA_NXZ");
    instantiated = exported<decltype(instantiated)>(rl, "?isInstantiated@GameObjectState@r@@QEBA_NXZ");
    serverLoadEpisode = exported<LoadEpisode>(core, "?startLoadingEpisode@ServerGameSession@coregame@@QEAAXAEBV?$InplaceString@$0EA@@r@@0_N@Z");
    clientLoadEpisode = exported<LoadEpisode>(core, "?startLoadingEpisode@ClientGameSession@coregame@@QEAAXAEBV?$InplaceString@$0EA@@r@@0_N@Z");

    updateRenderOutputPins = exported<decltype(updateRenderOutputPins)>(core, "?updateRenderOutputPins@DynamicCollisionComponent@coregame@@AEAAXXZ");
    syncBreakEvents = exported<BreakEvents>(core, "?syncBreakEvents@DynamicCollisionComponent@coregame@@QEAAXAEAV?$Vector@VBreakEvent@CollisionPackage@physics@@V?$ScratchPadAllocator@VBreakEvent@CollisionPackage@physics@@@r@@@r@@00@Z");
    getPackageRoot = exported<decltype(getPackageRoot)>(physics, "?getWorldFromLocalTransform@CollisionPackage@physics@@QEBA?AVSIMDTransform@m@@M@Z");
    bodyCount = exported<decltype(bodyCount)>(physics, "?getBodyCount@CollisionPackage@physics@@QEBA_KXZ");
    getBodyLayer = exported<decltype(getBodyLayer)>(physics, "?getLayer@CollisionPackage@physics@@QEBAGH@Z");
    setBodyLayer = exported<decltype(setBodyLayer)>(physics, "?setLayer@CollisionPackage@physics@@QEAAXHG@Z");
    getBodyGravity = exported<decltype(getBodyGravity)>(physics, "?getGravityEnabled@CollisionPackage@physics@@QEBA_NH@Z");
    setBodyGravity = exported<decltype(setBodyGravity)>(physics, "?setGravityEnabled@CollisionPackage@physics@@QEAAXH_N@Z");

    getPivot = exported<decltype(getPivot)>(physics, "?getWorldFromPivot@CollisionPackage@physics@@QEBA?AVSIMDTransform@m@@H@Z");
    setPivot = exported<decltype(setPivot)>(physics, "?setWorldFromPivot@CollisionPackage@physics@@QEAAXHVSIMDTransform@m@@@Z");
    setWorldTransform = exported<decltype(setWorldTransform)>(core, "?setWorldTransform@TransformComponentState@coregame@@AEAAXVSIMDTransform@m@@@Z");
    setPreviousWorldTransform = exported<decltype(setPreviousWorldTransform)>(core, "?setPreviousWorldTransform@TransformComponentState@coregame@@AEAAXVSIMDTransform@m@@@Z");

    clientSpawner = exported<decltype(clientSpawner)>(core, "?getInstance@DynamicEntitySpawner@coregame@@SAPEAV12@W4NetworkRole@net@@@Z");
    spawnProp = exported<decltype(spawnProp)>(core, "?networkSpawn@DynamicEntitySpawner@coregame@@QEAAXAEBVGlobalID@r@@0@Z");
    despawnProp = exported<decltype(despawnProp)>(core, "?networkDespawn@DynamicEntitySpawner@coregame@@QEAAXAEBVGlobalID@r@@@Z");
    setItemHolder = exported<decltype(setItemHolder)>(core, "?setHolder@ItemComponentState@coregame@@QEAAXV?$GameObjectStatePointer@VGameObjectState@r@@U?$enable_if@$00X@std@@@r@@@Z");
    equipItem = exported<decltype(equipItem)>(core, "?onEquip@ItemComponentState@coregame@@QEAAXXZ");

    buildDelta = exported<BuildDelta>(net, "?createCombinedDeltaPacket@NetworkStateFacade@net@@QEAAXIIAEAVBufferedMemoryStream@r@@W4NetworkRole@2@AEBVManagerMask@2@2@Z");
    applyDelta = exported<ApplyDelta>(net, "?applyCombinedDeltaPacket@NetworkStateFacade@net@@QEAA_NIIIAEAVBufferedMemoryStream@r@@W4NetworkRole@2@@Z");

    originalMutex = exported<Mutex>(rl, "??0NamedMutex@r@@QEAA@AEBV?$InplaceString@$0IA@@1@_N@Z");
    namedMutex = exported<NamedMutex>(rl, "??0NamedMutex@r@@QEAA@PEBD_N@Z");
    updateEndOfFrame = exported<AIFrame>(bonsai, "?updateEndOfFrame@BonsaiManager@bonsai@@QEAAXM@Z");
    waitForAIJobs = exported<decltype(waitForAIJobs)>(bonsai, "?waitForAIJobs@BonsaiManager@bonsai@@QEAAXXZ");

    createWorldBaseline = exported<WorldBaseline>(net, "?createWorldStateBaseline@NetworkStateFacade@net@@QEAAXW4NetworkRole@2@@Z");
    sendManagerReady = exported<decltype(sendManagerReady)>(net, "?sendManagerReady@NetworkGameClient@net@@QEAAXE@Z");

    avatarSelectionFinished = exported<decltype(avatarSelectionFinished)>(core, "?isAvatarSelectionFinished@ClientGameSession@coregame@@QEBA_NXZ");
    playerController = exported<decltype(playerController)>(core, "?getPlayerController@ClientGameSession@coregame@@QEAAPEAVClientPlayerController@2@XZ");
    avatarObject = exported<decltype(avatarObject)>(core, "?getAvatarObject@ClientPlayerController@coregame@@QEAAPEAVEntityState@2@XZ");
    copyOwnership = exported<decltype(copyOwnership)>(rl, "?copyOwnership@GlobalID@r@@QEAAXAEBV12@@Z");

    openArchive = exported<OpenArchive>(rl, "??0FileArchive@r@@QEAA@AEAVBaseFile@1@W4Endianness@1@@Z");
    teleport = exported<Teleport>(core, "?teleport@TransformComponentState@coregame@@QEAAXVSIMDTransform@m@@0@Z");
    allocateGameMemory = exported<decltype(allocateGameMemory)>(rl, "?allocateMemory@r@@YAPEAX_K0@Z");
    makeMemoryFile = exported<decltype(makeMemoryFile)>(rl, "??0BufferedMemoryFile@r@@QEAA@PEBD_K@Z");

    globalIDMap = exported<decltype(globalIDMap)>(rl, "?getInstance@GlobalIDMap@r@@SAPEAV12@XZ");
    findObject = exported<decltype(findObject)>(rl, "?getPointer@GlobalIDMap@r@@QEBAPEAXAEBVGlobalID@2@@Z");
    serverController = exported<decltype(serverController)>(core, "?getPlayerController@ServerGameSession@coregame@@QEAAPEAVServerPlayerController@2@H@Z");
    serverPlayerCount = exported<decltype(serverPlayerCount)>(core, "?getPlayerCount@ServerGameSession@coregame@@QEBAHXZ");
    bindAvatar = exported<decltype(bindAvatar)>(core, "?setAvatarObject@ServerPlayerController@coregame@@QEAAXAEBV?$GameObjectStatePointer@VEntityState@coregame@@U?$enable_if@$00X@std@@@r@@@Z");
    selectAvatars = exported<decltype(selectAvatars)>(core, "?trySelectAvatarForAllPlayers@ServerGameSession@coregame@@QEAAXXZ");

    enableManager = exported<EnableManager>(net, "?set@ManagerMask@net@@QEAAXE@Z");
    sendServerAction = exported<ServerAction>(core, "?sendAction@GameServerBase@coregame@@QEAAXAEBUID@StateMachineDefinition@r@@PEAUEventParameters@45@@Z");
    serverRunning = exported<decltype(serverRunning)>(core, "?isRunning@GameServerBase@coregame@@QEBA_NXZ");
    sendClientAction = exported<ClientAction>(core, "?sendActionThreadSafe@GameClientBase@coregame@@QEAAXAEBUID@StateMachineDefinition@r@@@Z");

    configureFrameCap(fps);

    if (!initializePhysics || !interpolateBone || !serverLoadEpisode || !clientLoadEpisode || !buildDelta || !applyDelta ||
        !updateRenderOutputPins || !bodyCount || !getPivot || !setPivot ||
        !getBodyLayer || !setBodyLayer || !getBodyGravity || !setBodyGravity ||
        !rpcCallerIndex || !streamedResourceType || !readyResource || !instantiated || !syncBreakEvents || !getPackageRoot ||
        !setWorldTransform || !setPreviousWorldTransform || !clientSpawner || !spawnProp || !despawnProp || !setItemHolder || !equipItem ||
        !originalMutex || !namedMutex ||
        !avatarSelectionFinished || !enableManager || !sendServerAction ||
        !serverRunning || !playerController || !avatarObject || !copyOwnership ||
        (fps && !present) || !updateEndOfFrame || !waitForAIJobs || !createWorldBaseline ||
        !sendManagerReady || !sendClientAction || !openArchive || !allocateGameMemory || !makeMemoryFile ||
        !globalIDMap || !findObject || !serverController || !serverPlayerCount || !bindAvatar || !selectAvatars ||
        !teleport || !lobby::prepare(plugin, exe, core, net, rl, ui) || !install()) {
        logMessage("LAN setup did not match this build. No changes applied.");
        return;
    }

    char message[64];
    if (latencyMs) {
        sprintf_s(message, "Simulated outgoing network latency: %d ms.", latencyMs);
        logMessage(message);
    }
    if (fps)
        sprintf_s(message, "LAN launch armed. Frame cap: %.2f FPS.", fps);
    else
        strcpy_s(message, "LAN launch armed. Using game frame pacing.");
    logMessage(message);
}
}

BOOL WINAPI DllMain(HINSTANCE plugin, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
        lan::initialize(plugin);
    else if (reason == DLL_PROCESS_DETACH)
        lan::closeFrameCap();

    return TRUE;
}
