#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atomic>
#include <stddef.h>
#include <stdint.h>

#include "Lobby.h"
#include "NorthlightTypes.h"
#include "Predictions.h"

namespace lan {

using Byte = unsigned char;
using lobby::Destination;
using lobby::Sector;
using lobby::activeMode;
using lobby::clearString;
using lobby::findDestination;
using lobby::gameSession;
using lobby::hosting;
using lobby::jumpPointForMode;
using lobby::logMessage;
using lobby::readyForBindings;
using lobby::sessionManagerPtr;
using lobby::startupOptionsPtr;
using lobby::worldName;

using LoadEpisode = void (*)(void*, const NLString64&, const NLString64&, bool);
using LoadingParameters = NLLoadingParameters* (*)(NLLoadingParameters*, int, const NLString*, const NLString*,
                                                    const NLString*, bool, int);
using PauseAction = void (*)(NLPauseState* pause, const uint32_t* action);
using ServerAction = void (*)(NLGameServer* server, const uint32_t* action, void* parameters);
using ClientAction = void (*)(NLGameClient* client, const uint32_t* action);
using GameCondition = bool (*)(const void* condition);

using Mutex = NLNamedMutex* (*)(NLNamedMutex* result, const NLLevelName* inplaceName, bool owned);
using NamedMutex = NLNamedMutex* (*)(NLNamedMutex* result, const char* name, bool owned);

using OpenArchive = NLFileArchive* (*)(NLFileArchive* archive, NLBaseFile* file, int endianness);

using WorldBaseline = void (*)(NLWorldFacade* facade, int role);
using EnableManager = void (*)(NLManagerMask* mask, Byte manager);
using BuildDelta = void (*)(NLWorldFacade*, unsigned, unsigned, NLStream*, int, const NLManagerMask*, const NLManagerMask*);
using ApplyDelta = bool (*)(NLWorldFacade*, unsigned, unsigned, unsigned, NLStream*, int);
using LoadStreamingFrame = void (*)(NLStreamingManager*, uint32_t, float, uint32_t, const NLLoadFilter*, int);
using LoadPredictedFrame = void (*)(NLStreamingManager*, uint32_t, const NLLoadFilter*, int);

using AIFrame = void (*)(NLBonsaiManager* manager, float deltaTime);
using Teleport = void (*)(NLTransformComponent* component, const NLTransform* previous, const NLTransform* next);

typedef int (*RPCCallerIndex)(const void* context);
typedef bool (*ServerRunning)(const NLGameServer* server);
typedef void (*WaitForAIJobs)(NLBonsaiManager* manager);
typedef void (*SendManagerReady)(NLNetworkClient* client, Byte manager);
typedef void* (*AllocateGameMemory)(size_t size, size_t alignment);
typedef NLBufferedMemoryFile* (*MakeMemoryFile)(NLBufferedMemoryFile* file, const char* bytes, size_t size);
typedef NLGlobalIDMap* (*GetGlobalIDMap)(void);
typedef void* (*FindObject)(const NLGlobalIDMap* map, const uint64_t* id);
typedef bool (*AvatarSelectionFinished)(const NLClientSession* session);
typedef NLClientController* (*GetClientController)(NLClientSession* session);
typedef NLEntity* (*GetAvatarObject)(NLClientController* controller);
typedef NLServerController* (*GetServerController)(NLServerSession* session, int slot);
typedef int (*GetServerPlayerCount)(const NLServerSession* session);
typedef void (*BindAvatar)(NLServerController* controller, const uint32_t* instanceHandle);
typedef void (*SelectAvatars)(NLServerSession* session);
typedef void (*CopyOwnership)(uint64_t*, const uint64_t*);

typedef void (*InitializePhysics)(void);
typedef void (*UpdateRenderOutputPins)(NLDynamicCollision*);
typedef size_t (*GetBodyCount)(const NLCollisionPackage*);
typedef uint16_t (*GetBodyLayer)(const NLCollisionPackage*, int body);
typedef void (*SetBodyLayer)(NLCollisionPackage*, int body, uint16_t layer);
typedef bool (*GetBodyGravity)(const NLCollisionPackage*, int body);
typedef void (*SetBodyGravity)(NLCollisionPackage*, int body, bool enabled);
typedef NLTransform* (*GetPivot)(const NLCollisionPackage*, NLTransform* result, int body);
typedef NLTransform* (*GetPackageRoot)(const NLCollisionPackage*, NLTransform* result, float fraction);
typedef void (*SetPivot)(NLCollisionPackage*, int body, const NLTransform* pose);
typedef void (*SetWorldTransform)(NLTransformComponent*, const NLTransform*);
typedef void* (*GetClientSpawner)(int role);
typedef void (*SpawnProp)(void* spawner, const uint64_t* entityID, const uint64_t* archetype);
typedef void (*DespawnProp)(void* spawner, const uint64_t* entityID);
typedef void (*SetItemHolder)(NLItemState*, uint32_t);
typedef void (*EquipItem)(NLItemState*);
typedef void* (*StreamedResourceType)(const void*);
typedef bool (*ReadyResource)(const void*);
typedef bool (*Instantiated)(const NLEntity*);

typedef void (*LoadPage)(NLPage*);
typedef void (*DestroyString)(NLString*);
typedef void (*PresentFrame)(void* renderer);
typedef void (*ConnectClient)(NLNetworkClient* client);
typedef void (*StartServer)(NLNetworkServer* server, unsigned updateRate);
typedef void (*InGameAction)(NLInGameState* state, const uint32_t* action);

constexpr size_t loadingEnter = 0x4DB5D0, loadingEnterSlot = 0xD755C0;
constexpr size_t loadingTick = 0x4DB520, loadingTickSlot = 0xD755B0;
constexpr size_t serverLoadingEnter = 0x4EAF90, serverLoadingEnterSlot = 0xD77D50;
constexpr size_t serverLoadingTick = 0x4EAE10, serverLoadingTickSlot = 0xD77D40;
constexpr size_t inGameEnter = 0x4D9020, inGameEnterSlot = 0xD75068;
constexpr size_t inGameTick = 0x4D77C0, inGameTickSlot = 0xD75058;
constexpr size_t inGameAction = 0x4D7CD0, inGameActionSlot = 0xD75060;

constexpr size_t pauseTick = 0x4E1D70, pauseTickSlot = 0xD763E8;
constexpr size_t connectionLostAction = 0x4DB590, pauseActionSlot = 0xD763F0;
using predictions::clientTimeSlot;

constexpr size_t soundUpdate = 0x3A5760, soundUpdateSlot = 0xD58E68, updateSoundParameters = 0x3A6410;
constexpr size_t setupTimeline = 0x54B300, setupTimelineSlot = 0xD83600;

constexpr size_t clientCharacters = 0x1111108, serverCharacters = 0x1111110;
constexpr size_t registerCharacter = 0x110540;


constexpr size_t multiplayerClientVtable = 0xD672A8;

constexpr size_t clientActionSlot = 0xCDB250, focusLost = 0x11902D0;
constexpr size_t developerMode = 0x30DA30, developerModeSlot = 0xD4AF60;

// Returns from the local server auto-pause checks in coregame's GameWindow.

constexpr size_t outfitInit = 0x191E30, outfitInitSlot = 0xD1EC98, appendOutfit = 0x196620;
constexpr size_t serverStreamingReady = 0x11A1E3D;
using predictions::playerCameraState;



constexpr size_t serverReadInput = 0x52AAC0, serverReadInputSlot = 0xD7F118;
constexpr size_t serverQueueInput = 0xC3CC73, serverQueueInputSlot = 0xD7F110;


constexpr size_t hudUpdate = 0x58EC60, hudBind = 0x58D2B0, hudUpdateSlot = 0xD890C0, hudBindSlot = 0xD890C8;
constexpr size_t postGameEventSlot = 0xCDC3A0, postGameEventEntry = 0x195E70; // entry in coregame

constexpr size_t teleportSlot = 0xCDC400, jumpPointTeleportReturn = 0x4247F0;

constexpr size_t streamingManagerVtable = 0xB5830; // network_rmdwin7_f.dll
constexpr size_t networkClientConnect = 0x44440, networkServerStart = 0x46280;

struct NLFlowNodeType;
using FlowType = NLFlowNodeType* (*)(uint32_t);
using PinByName = int (*)(NLFlowNodeType*, const char*);
using PinAt = NLDeathPin* (*)(NLFlowNodeType*, unsigned);
using ClearAvatar = void (*)(NLServerSession*, NLEntity*);
using BreakEvents = void (*)(NLDynamicCollision*, NLVector*, NLVector*, NLVector*);

constexpr uint64_t clientOwner = 2ULL << 62, serverOwner = 3ULL << 62;
// Each stock Shield can hold 50 separate bodies. Leave room for Launch and
// recently released bodies while both players keep their Shields raised.
constexpr int playerLimit = 2, propLimit = 128;
constexpr int enemyLimit = 32, bonesPerPage = 32;
enum HealthEffect : uint8_t { noHealthSample, healthy, lowHealth, criticalHealth, dead };

struct PropPose {
    uint64_t id, archetype;
    float rotation[4], position[3];
    int32_t body;
    float rootRotation[4], rootPosition[3];
    uint16_t layer;
    uint8_t gravity, reserved;
};

struct EquippedWeapon {
    uint64_t id, archetype;
};

struct GuestHudState {
    NLHUDHealth health;
    NLHUDWeaponData weapon;
    NLReticleInputs reticle;
    NLHUDAbilityResource resource;
    bool aiming;
};

struct RoundScore {
    uint16_t kills[playerLimit], deaths[playerLimit];
    uint8_t mode, alive, finished, killLimit;
};

struct EnemyPose {
    uint64_t id, archetype, mesh, material;
    float rotation[4], position[3];
    uint8_t dynamic, hidden, meshHidden;
};

struct BoneMatrix { float values[12]; };

struct Fracture {
    uint64_t id, archetype;
    NLTransform world;
    uint32_t visibility;
    uint16_t total, first;
    uint8_t count, visible, subMesh;
};

struct ReplayReply {
    uint32_t request, sharedRecording;
    float position[3];
    uint8_t result, teleport;
    uint8_t reserved[2];
};

struct HostCameraState {
    NLTransform bones[2]; // CameraC and its parent, before the view transform
    uint8_t mode; // Zero until the host publishes a mode; otherwise native mode + 1
    uint8_t boneMask;
    uint8_t reserved[14];
};

struct GameplayFrame {
    uint32_t frame;
    HealthEffect healthEffect[playerLimit];
    uint8_t propCount, version;
    predictions::WorldAbilityMotion abilityMotion[playerLimit];
    EquippedWeapon equipment[playerLimit];
    GuestHudState guestHud;
    RoundScore score;
    HostCameraState camera;
    uint8_t enemyCount, arenaEnemyCount;
    ReplayReply replayReply;
    Fracture fracture;
    PropPose props[propLimit];
    EnemyPose enemies[enemyLimit];
    BoneMatrix bones[bonesPerPage];
};

struct FrameFooter {
    uint32_t size, magic;
};

constexpr uint32_t frameMagic = 0x4D525343; // CSRM
constexpr uint8_t gameplayVersion = 16;

static_assert(sizeof(PropPose) == 80 && sizeof(EnemyPose) == 64 && sizeof(BoneMatrix) == 48);

struct EnemyModels {
    unsigned missing, hidden, waiting, rendered;
};
struct PlayerRespawn {
    NLTransform spawn;
    bool placed, pending, died;
    float remaining;
};

struct ModeRound {
    NLLeaderboardState* board;
    NLModeState* rules;
    bool finished, encounterRequested, encounteredEnemies, cleared;
    float restartRemaining, encounterDelay;
};

extern Byte* image;
extern Byte* coreImage;
extern Byte* netImage;
extern Byte* physicsImage;
extern bool forceWindowed;
extern bool headless;
extern std::atomic_bool loadingLanWorld;
extern std::atomic<const Destination*> serverTravel;
extern NamedMutex namedMutex;
extern RPCCallerIndex rpcCallerIndex;
extern std::atomic_uint loadedPlayers;
extern ServerAction sendServerAction;
extern ClientAction sendClientAction;
extern ServerRunning serverRunning;
extern WorldBaseline createWorldBaseline;
extern EnableManager enableManager;
extern SendManagerReady sendManagerReady;
extern BuildDelta buildDelta;
extern ApplyDelta applyDelta;
extern LoadStreamingFrame loadStreamingFrame;
extern OpenArchive openArchive;
extern AllocateGameMemory allocateGameMemory;
extern MakeMemoryFile makeMemoryFile;
extern GetGlobalIDMap globalIDMap;
extern FindObject findObject;
extern AvatarSelectionFinished avatarSelectionFinished;
extern GetClientController playerController;
extern GetAvatarObject avatarObject;
extern GetServerController serverController;
extern GetServerPlayerCount serverPlayerCount;
extern BindAvatar bindAvatar;
extern SelectAvatars selectAvatars;
extern CopyOwnership copyOwnership;
extern uint64_t spawnedWeapons[playerLimit];
extern uint64_t spawnedEnemies[enemyLimit];
extern EnemyModels lastModels;
extern GameplayFrame serverGameplay, clientGameplay;
extern SRWLOCK frameLock;
extern bool receivedGameplay;
extern ULONGLONG receivedAt;
extern uint32_t simulationFrame;
extern PlayerRespawn respawns[playerLimit];
extern ModeRound roundState;
extern uint64_t followedAvatar;
extern NLGameClientController* replayController;
extern uint32_t displayRoots[enemyLimit];
extern InitializePhysics initializePhysics;
extern UpdateRenderOutputPins updateRenderOutputPins;
extern BreakEvents syncBreakEvents;
extern GetBodyCount bodyCount;
extern GetBodyLayer getBodyLayer;
extern SetBodyLayer setBodyLayer;
extern GetBodyGravity getBodyGravity;
extern SetBodyGravity setBodyGravity;
extern SetPivot setPivot;
extern GetPivot getPivot;
extern GetPackageRoot getPackageRoot;
extern Teleport teleport;
extern SetWorldTransform setPreviousWorldTransform, setWorldTransform;
extern Instantiated instantiated;
extern LoadingParameters makeLoadingParameters;
extern LoadPage loadPage;
extern DestroyString destroyString;
extern AIFrame updateEndOfFrame;
extern WaitForAIJobs waitForAIJobs;
extern const Destination* pausedTravel;
extern StreamedResourceType streamedResourceType;
extern ReadyResource readyResource;
extern GetClientSpawner clientSpawner;
extern SpawnProp spawnProp;
extern DespawnProp despawnProp;
extern SetItemHolder setItemHolder;
extern EquipItem equipItem;
extern LoadEpisode serverLoadEpisode, clientLoadEpisode;
extern bool inputReplayAvailable;
enum ReplayHudStatus { replayHudIdle, replayHudRecording, replayHudWaiting, replayHudPlaying, replayHudPlayingGuest };
ReplayHudStatus replayHudStatus();
bool guestReplayReady();
ReplayReply inputReplayReply();
void showReplayHud(NLHudPage* hud);

template<typename T>
T& at(size_t rva)
{
    return *(T*)(image + rva);
}

template<typename State, typename... Args>
void callStateMethod(size_t rva, State* state, Args... args)
{
    using Method = void (*)(State*, Args...);
    Method method = (Method)(image + rva);

    method(state, args...);
}

template<typename State, typename... Args>
void callCoreMethod(size_t rva, State* state, Args... args)
{
    using Method = void (*)(State*, Args...);
    Method method = (Method)(coreImage + rva);

    method(state, args...);
}

NLEntity* entityForID(uint64_t id);

template<size_t N, typename Sample>
void removeMissingReplicas(uint64_t (&spawned)[N], const Sample* samples, unsigned count)
{
    for (uint64_t& id : spawned) {
        if (!id)
            continue;
        unsigned i = 0;
        while (i < count && (samples[i].id | clientOwner) != id)
            i++;
        if (i == count) {
            if (entityForID(id))
                despawnProp(clientSpawner(1), &id);
            id = 0;
        }
    }
}

template<size_t N>
NLEntity* spawnReplica(uint64_t (&spawned)[N], uint64_t id, uint64_t archetype)
{
    uint64_t* slot = nullptr;
    for (uint64_t& entry : spawned) {
        if (entry == id) {
            slot = &entry;
            break;
        }
        if (!entry && !slot)
            slot = &entry;
    }
    if (!slot)
        return nullptr;
    spawnProp(clientSpawner(1), &id, &archetype);
    NLEntity* entity = entityForID(id);
    if (entity)
        *slot = id;
    return entity;
}

class WritableRegion {
public:
    WritableRegion(size_t rva, size_t length, Byte* module = image, DWORD protection = PAGE_READWRITE) : data(module + rva), size(length)
    {
        writable = VirtualProtect(data, size, protection, &previous) != FALSE;
    }

    ~WritableRegion()
    {
        DWORD unused;

        if (writable)
            VirtualProtect(data, size, previous, &unused);
    }

    bool writable;

private:
    Byte* data;
    size_t size;
    DWORD previous{};
};

NLEntity* avatarForSlot(uint64_t owner, int slot);
NLEntity* serverEntity(uint32_t handle);
NLComponent* componentWithTable(NLEntity* entity, const Byte* table);
NLTransformComponent* entityTransform(NLEntity* entity);
bool validPosition(const float* p);
bool validRotation(const float* q);
bool propOrActorID(uint64_t id);
int avatarSlot(uint64_t id);

void startModeRound(NLServerSession* session, NLEntity* host, NLEntity* guest);
void updateModeRound(NLServerSession* session, RoundScore& score, float deltaTime);
void bindPlayerDeathPin();
void updatePlayerRespawn(PlayerRespawn& respawn, NLEntity* avatar, NLGameHealth* health,
                         NLGameServerController* controller, NLTransformComponent* transform,
                         NLCharacterControllerState* state, float deltaTime);

void selectPlayerAvatars(NLServerSession* session);
void followLocalAvatar(NLEntity* avatar, NLGameClientController* controller);
void enterInGame(NLInGameState* state);

void updateInputTarget(NLEntity* avatar, const NLCharacterInputFrame* frame);
void readServerInput(NLGameServerController* controller, void* buffer);
void bindPlayerPins(playerLayer::Mode mode);

void collectEquippedWeapon(EquippedWeapon& equipped, const NLGameInventory* inventory);
void applyEquippedWeapons(const GameplayFrame& frame);

void finishServerAIFrame(NLBonsaiManager* manager, float deltaTime);
void resetGameplayForMenu();
void bindPresentationPins();
void handleInGameAction(NLInGameState* inGame, const uint32_t* action);
void updateLanInGame(NLInGameState* inGame, float deltaTime);

extern int latencyMs;
extern PresentFrame present;
extern LONGLONG frameTicks;
constexpr size_t renderWorldSlot = 0xCDD6F8, presentSlot = 0xCDD718, renderVideoSlot = 0xCDD750;
bool validateHeadlessRendering(HMODULE renderer);
void disableFrameRendering();
void configureFrameCap(double fps);
void closeFrameCap();
void presentCappedFrame(void* renderer);
void connectDelayedClient(NLNetworkClient* client);
void startDelayedServer(NLNetworkServer* server, unsigned updateRate);

struct ClientMessage;
void collectEnemies(GameplayFrame& frame, NLServerSession* session);
void applyEnemies(const GameplayFrame& frame);
void initializeGuestOutfit(NLOutfitState* outfit);
void handlePauseAction(NLPauseState* pause, const uint32_t* action);
void updateMultiplayerPause(NLPauseState* pause, float deltaTime);
void keepLanLoadoutResponsive(NLInGameState* inGame);
void finishLanAIJobs(NLBonsaiManager* manager, float deltaTime);
void signalGuestEpisodeReady(NLLoadingState* state);
NLLoadingParameters* makeLevelParameters(NLLoadingParameters* result, int mode, const NLString* world,
                                         const NLString* episode, const NLString* jumpPoint, bool loadJumpPointLayer, int saveSlot);
void restartPlacedEncounter(NLEntity* entity, NLPreplacedEncounter* encounter, NLEncounterSpawner* spawner);
void revealEncounterCharacters(const NLVector& characters);
void resetCapsule(NLCharacterControllerState* state, NLPhysicsController* body, const NLTransform& pose);
bool installReplayInputCopy(NLCharacterInputFrame* (*replacement)(NLCharacterInputFrame*, const NLCharacterInputFrame*));
void collectPropPoses(GameplayFrame& frame);
void tuneStairSweep(Byte* physics);
NLManagerMask networkedLayers(NLWorldFacade* facade, const NLManagerMask& enabled);

void setupLanTimeline(NLTimelineComponent* timeline);
void enableLevelManager(NLManagerMask* mask, Byte manager);
void queueServerInput(NLGameServerController* controller, void* packets);
bool allowBackgroundWindow(const void* condition);
void dispatchClientAction(NLGameClient* client, const uint32_t* action);
void dispatchServerAction(NLGameServer* server, const uint32_t* action, void* parameters);
void updateGuestSound(NLSoundManager* sound);
bool useLocalPresentationCharacter();
void onHudDeath(NLComponent* source);
void bindAnimationPins();
NLNamedMutex* createProfileMutex(NLNamedMutex* result, const NLLevelName*, bool owned);
void resolveHighlightOwner(uint64_t* target, const uint64_t* owner);
void queueClientMessage(NLMultiplayerClient* client, ClientMessage* event);
void bindPropRenderPin();
void rememberBreak(NLDynamicCollision* collision, NLVector* a, NLVector* b, NLVector* c);
void collectFracture(GameplayFrame& frame, float dt);
void trackHeldProps(NLEntity* avatar);
void applyFracture(const GameplayFrame& frame);
void applyPropPoses(const GameplayFrame& frame);
void initializeLanPhysics();
void clearServerPhysics();
void clearClientPhysics();
void buildGameplayDelta(NLWorldFacade* facade, unsigned from, unsigned to, NLStream* packet, int role,
                        const NLManagerMask* enabled, const NLManagerMask* initial);
bool applyGameplayDelta(NLWorldFacade* facade, unsigned from, unsigned to, unsigned inputFrame, NLStream* packet, int role);
int identifyLoadingPlayer(const void* context);
NLFileArchive* openPlayerLayer(NLFileArchive* archive, NLBaseFile* file, int endianness);
void placeAtJumpPoint(NLTransformComponent* component, const NLTransform* previous, const NLTransform* next);
void loadSector(LoadEpisode load, void* session, const Destination* map);
void createGuestWorldBaseline(NLWorldFacade* facade, int role);
void enterServerLoading(NLServerLoadingState* state);
void clearEpisodeName(NLString* name);
void updateServerLoading(NLServerLoadingState* state, float deltaTime);
void enterLoading(NLLoadingState* state);
void updateLoading(NLLoadingState* state, float deltaTime);
void loadPlayerLayerFrame(NLStreamingManager* manager, uint32_t from, float fraction, uint32_t to,
                          const NLLoadFilter* filter, int role);
void bindHudDeathPin();
bool postLanGameEvent(NLEntity* owner, const char* event);
void collectGuestHud(GuestHudState& hud, NLEntity* avatar, const NLGameHealth* health, NLGameInventory* inventory);
void showRoundScore(NLHudPage* hud, const RoundScore& score);
void updateHealthEffect(NLHudPage* hud, HealthEffect effect);
void updateGuestHud(NLHudPage* hud);
void resetHud();
void enterReplayWindow();
void stopInputReplay();
void clearLevelReplay();
void clearServerReplay();
const NLCharacterInputFrame* replayInput();
void receiveReplayReply(const ReplayReply& reply);
void readReplayInputQueue(NLGameServerController* controller, void* packets);
void readReplayServerInput(NLGameServerController* controller, void* buffer);
void showReplayView(const NLCharacterInputFrame& frame);
bool installInputReplay();
}
