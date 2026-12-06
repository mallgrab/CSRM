// Native LAN lobby and level loading for Control DX11 0.0.269.9979.
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>
#include <intrin.h>

#include <atomic>
#include <string>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "NorthlightTypes.h"
#include "PlayerLayer.h"

namespace {

using Byte = unsigned char;

using Join = void (*)(NLMainMenuState* menu, const NLNetworkAddress* address);
using MakeAddress = NLNetworkAddress* (*)(NLNetworkAddress* result, const char* ip, unsigned short port);

using MakeLevelName = NLLevelName* (*)(NLLevelName* result, const char* text);
using SelectLevel = void (*)(NLLobbyState* lobby, const NLLevelName* world, const NLLevelName* episode);
using SelectMode = void (*)(NLLobbyState* lobby, Byte mode);
using LoadEpisode = void (*)(void*, const NLString64&, const NLString64&, bool);
using LoadingParameters = NLLoadingParameters* (*)(NLLoadingParameters* result, int mode, const NLString* world,
                                                  const NLString* episode, const NLString* jumpPoint, bool loadJumpPointLayer, int saveSlot);

using PauseAction = void (*)(NLPauseState* pause, const uint32_t* action);
using ServerAction = void (*)(NLGameServer* server, const uint32_t* action, void* parameters);
using ClientAction = void (*)(NLGameClient* client, const uint32_t* action);
using GameCondition = bool (*)(const void* condition);

using Mutex = NLNamedMutex* (*)(NLNamedMutex* result, const NLLevelName* inplaceName, bool owned);
using NamedMutex = NLNamedMutex* (*)(NLNamedMutex* result, const char* name, bool owned);

using OpenArchive = NLFileArchive* (*)(NLFileArchive* archive, NLBaseFile* file, int endianness);

using ReadResource = void (*)(NLResourceHandler* handler, NLUIGTRequest* request, NLUIGTResponse* response);
using BindEvent = void (*)(NLPage* page, int kind, const NLString64* name, NLEventHandler* handler);

using WorldBaseline = void (*)(NLWorldFacade* facade, int role);
using EnableManager = void (*)(NLManagerMask* mask, Byte manager);
using BuildDelta = void (*)(NLWorldFacade*, unsigned, unsigned, NLStream*, int, const NLManagerMask*, const NLManagerMask*);
using ApplyDelta = bool (*)(NLWorldFacade*, unsigned, unsigned, unsigned, NLStream*, int);
using LoadStreamingFrame = void (*)(NLStreamingManager*, uint32_t, float, uint32_t, const NLLoadFilter*, int);

using AIFrame = void (*)(NLBonsaiManager* manager, float deltaTime);
using Teleport = void (*)(NLTransformComponent* component, const NLTransform* previous, const NLTransform* next);

// RVAs in the supported executable. These are native menu handlers; the game
// constructs, submits and destroys its own GameSessionParameters.
constexpr size_t hostFromMenu = 0x4DECB0;
constexpr size_t joinFromMenu = 0x4DED40;
constexpr size_t menuTick = 0x4DE2F0, menuTickSlot = 0xD75C38;
constexpr size_t menuEnter = 0x4DE580, menuEnterSlot = 0xD75C48;
constexpr size_t menuLeave = 0x4DE790, menuLeaveSlot = 0xD75C50;

constexpr size_t lobbyTick = 0x55230, lobbyTickSlot = 0xD75868;
constexpr size_t lobbyEnter = 0x4DCB20, lobbyEnterSlot = 0xD75878, assignPlayerNames = 0x4DD0F0;
constexpr size_t lobbyLeave = 0x4DCD70, lobbyLeaveSlot = 0xD75880;
constexpr size_t selectLobbyLevel = 0x4DCFF0, selectLobbyMode = 0x4DD030, startLobbyLevel = 0x4DCFA0;
constexpr size_t makeLevelName = 0x651A0; // r::InplaceString<128>(const char*)

constexpr size_t loadingEnter = 0x4DB5D0, loadingEnterSlot = 0xD755C0;
constexpr size_t loadingTick = 0x4DB520, loadingTickSlot = 0xD755B0;
constexpr size_t serverLoadingEnter = 0x4EAF90, serverLoadingEnterSlot = 0xD77D50;
constexpr size_t serverLoadingTick = 0x4EAE10, serverLoadingTickSlot = 0xD77D40;

constexpr size_t inGameEnter = 0x4D9020, inGameEnterSlot = 0xD75068;
constexpr size_t inGameTick = 0x4D77C0, inGameTickSlot = 0xD75058;
constexpr size_t inGameAction = 0x4D7CD0, inGameActionSlot = 0xD75060;
constexpr size_t pauseTick = 0x4E1D70, pauseTickSlot = 0xD763E8;
constexpr size_t connectionLostAction = 0x4DB590, pauseActionSlot = 0xD763F0;
constexpr size_t preUpdateAction = 0x11902AC, multiplayerWorldUpdateVtable = 0xD6CB60;

constexpr size_t soundUpdate = 0x3A5760, soundUpdateSlot = 0xD58E68, updateSoundParameters = 0x3A6410;
constexpr size_t setupTimeline = 0x54B300, setupTimelineSlot = 0xD83600;

constexpr size_t clientCharacters = 0x1111108, serverCharacters = 0x1111110;
constexpr size_t serverPositions = 0x1115260;

constexpr size_t loadPageSlot = 0xCE1168;
constexpr size_t splashPageVtable = 0xD8E4F8;
constexpr size_t mainMenuVtable = 0xD8CD20, lobbyPageVtable = 0xD8C4A8, bindEventSlot = 0xCE11D8;
constexpr size_t readResourceRva = 0x2AFC0, readResourceSlot = 0xF3EF0; // ui_rmdwin7_f.dll

constexpr size_t aiEndFrameSlot = 0xCDAC08, aiWaitSlot = 0xCDAC10;

constexpr size_t worldBaselineSlot = 0xCDCAC0, managerReadySlot = 0xCDCAF0;
constexpr size_t multiplayerClientVtable = 0xD672A8;

constexpr size_t clientActionSlot = 0xCDB250, focusLost = 0x11902D0;
constexpr size_t developerMode = 0x30DA30, developerModeSlot = 0xD4AF60;

// Returns from the local server auto-pause checks in coregame's GameWindow.
constexpr size_t windowFocusCheck = 0xA9C28, windowMinimizeCheck = 0xA9C84;

constexpr size_t outfitInit = 0x191E30, outfitInitSlot = 0xD1EC98, appendOutfit = 0x196620;
constexpr size_t activeCamera = 0x1166F18, playerCamera = 0x1166F28;
constexpr size_t playerCameraState = 0x1166F10, connectPlayerCamera = 0x4B8170;

constexpr size_t loadingParametersSlot = 0xCDBAC8, serverStreamingReady = 0x11A1E3D;
constexpr size_t enableManagerSlot = 0xCDCBD8, serverActionSlot = 0xCDB078;
constexpr size_t jumpStarted = 0x11902F8, jumpFinished = 0x11902FC;

constexpr size_t instanceMutexSlot = 0xCDF588;
constexpr size_t processEventsSlot = 0xCDB210;

constexpr size_t openArchiveSlot = 0xCDF288, selectAvatarsSlot = 0xCDBBD8;
constexpr size_t entityPredictionSlot = 0xCDFA20; // GenericEntityState forwards to r::GameObjectState
constexpr size_t registerCharacter = 0x110540, updateTarget = 0x543880;
constexpr size_t serverReadInput = 0x52AAC0, serverReadInputSlot = 0xD7F118;
constexpr size_t animStateVtable = 0x5956F0; // coregame

constexpr size_t buildDeltaSlot = 0xCDCC28, applyDeltaSlot = 0xCDCB00;

constexpr size_t hudUpdate = 0x58EC60, hudBind = 0x58D2B0, hudUpdateSlot = 0xD890C0, hudBindSlot = 0xD890C8;
constexpr size_t showHudDeath = 0x58FAB0;
constexpr size_t getViewSlot = 0xCE11B8;

constexpr size_t deathTypeIndex = 0x118FD20, playerDied = 0x4CA930, setNormalizedHealth = 0x7BA80;
constexpr size_t teleportSlot = 0xCDC400, jumpPointTeleportReturn = 0x4247F0;

constexpr size_t startupOptionsPtr = 0x1166E20;
constexpr size_t sessionManagerPtr = 0x1166ED0;
constexpr size_t creationResultSlot = 0xCDBB38, menuFailureReturn = 0x4DEF85;

constexpr size_t streamingManagerVtable = 0xB5830; // network_rmdwin7_f.dll
constexpr size_t loadStreamingFrameSlot = streamingManagerVtable + 0xF0;

constexpr size_t defaultServerPort = 0x1189540;
constexpr size_t saveSlotFormat = 0xD20EE0, lobbyPagePath = 0xD8C470;

constexpr unsigned short port = 10000;
constexpr char worldName[] = "gameworld";

// The session replicates world, episode and mode, but not a jump point.
struct Destination {
    const char* episode;
    const char* label;
    const char* jumpPoint;
    const char* spawn;

    const char* survivalJump;
    const char* arena;
    uint64_t encounter;
    bool useEncounterFloor;
};

constexpr Destination destinations[] = {
    {"hub", "Executive", "Entry_Lobby", "Entrance Lobby", "Mail_Corridor", "Pneumatics", 0x2812D8B6BB80C09C, true},
    {"maintenance", "Maintenance", "Exec_Elevator_Lobby", "Executive Elevator Lobby", "Quarry", "Black Rock Quarry", 0x29CC5C3F4B8F009C, true},
    {"research", "Research", "Darling_Office", "Darling's Office", "Thresmold_Hub", "The Pit", 0x275BE0C6F22B409C, false},
    {"containment", "Containment", "Logistics_Lobby", "Logistics Lobby", "Archive_Langston_Office", "Archives", 0x1A5509D450CA809C, true}
};

Byte* image;
Byte* coreImage;
Byte* uiImage;
Byte* netImage;
Byte* physicsImage;

char address[INET_ADDRSTRLEN];
bool hosting;
bool sessionRequested;
bool connectPressed;
std::atomic_bool connectionFailed{false};

bool autoStart;
bool startPressed;
bool selectionRequested;
playerLayer::Mode selectedMode = playerLayer::cooperative;
std::atomic<playerLayer::Mode> activeMode{playerLayer::cooperative};
const Destination* selected = &destinations[0];

const Destination* menuTravel;
std::atomic<const Destination*> serverTravel{nullptr};
const Destination* pausedTravel;
std::atomic_bool loadingLanWorld{false};

std::atomic_bool mainMenuDocument{true};
std::atomic_bool lobbyDocument{false};
std::string setupHtml, lobbyHtml, travelControls;

HWND lobbyWindow;
wchar_t originalTitle[256];
int lastCount = -1;
int lastSlot = -1;

MakeAddress makeAddress;
void (*destroyAddress)(NLNetworkAddress* address);

Mutex originalMutex;
NamedMutex namedMutex;

void (*destroyString)(NLString* string);
void (*clearString)(NLString*);

LoadingParameters makeLoadingParameters;
LoadEpisode serverLoadEpisode, clientLoadEpisode;

void (*loadPage)(NLPage* page);
ReadResource readResource;
BindEvent bindEvent;
void (*triggerEvent)(NLPage*, const char*);
bool (*readyForBindings)(const NLPage*);

const char* (*creationResult)(unsigned int result);
const NLClientSession* (*gameSession)(const NLGameClient* client);
int (*clientIndex)(const NLClientSession* session);
int (*rpcCallerIndex)(const void* context);
std::atomic_uint loadedPlayers{0};

ServerAction sendServerAction;
ClientAction sendClientAction;
bool (*serverRunning)(const NLGameServer* server);

NLGameWindow* (*gameWindow)();
HWND (*windowHandle)(const NLGameWindow* window);
void (*processWindowEvents)(NLGameWindow* window);

HANDLE frameTimer;
LARGE_INTEGER counterFrequency;
LONGLONG frameTicks;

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
void (*setAvatarPrediction)(NLEntity* avatar, bool enabled);

NLServerController* (*serverController)(NLServerSession* session, int slot);
int (*serverPlayerCount)(const NLServerSession* session);
void (*bindAvatar)(NLServerController* controller, const uint32_t* instanceHandle);
void (*selectAvatars)(NLServerSession* session);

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
    uint32_t reserved;
};

struct WallContact {
    int8_t normalX, normalZ;
    uint16_t clearanceMM;
};

struct PlayerMotion {
    uint32_t inputFrame;
    float position[3], velocity[3], radius, height, contactOffset;
    uint8_t layer, supported, alive, teleport;
    WallContact walls[8];
    float rotation[4];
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
    uint8_t dynamic, hidden;
    uint16_t reserved;
};

struct BoneMatrix { float values[12]; };

struct Fracture {
    uint64_t id, archetype;
    NLTransform world;
    uint32_t visibility;
    uint16_t total, first;
    uint8_t count, visible, subMesh;
};

struct GameplayFrame {
    uint32_t frame;
    HealthEffect healthEffect[playerLimit];
    uint8_t propCount, version;
    PlayerMotion players[playerLimit];
    EquippedWeapon equipment[playerLimit];
    GuestHudState guestHud;
    RoundScore score;
    uint8_t enemyCount, arenaEnemyCount;
    Fracture fracture;
    PropPose props[propLimit];
    EnemyPose enemies[enemyLimit];
    BoneMatrix bones[bonesPerPage];
};

struct FrameFooter {
    uint32_t size, magic;
};

constexpr uint32_t frameMagic = 0x4D525343; // CSRM
constexpr uint8_t gameplayVersion = 8;

static_assert(sizeof(PropPose) == 80 && sizeof(EnemyPose) == 64 && sizeof(BoneMatrix) == 48);

struct TrackedProp {
    uint64_t id;
    int body;
    uint32_t lastHeld;
};

TrackedProp trackedProps[propLimit];
uint64_t spawnedProps[propLimit];
uint64_t spawnedWeapons[playerLimit];
uint64_t spawnedEnemies[enemyLimit];
struct EnemyModels {
    unsigned missing, hidden, waiting, rendered;
};
EnemyModels lastModels;

struct BrokenProp {
    uint64_t id, archetype;
    uint16_t nextBone;
    BrokenProp* next;
};
BrokenProp* brokenProps;
BrokenProp* nextBrokenProp;
SRWLOCK breakLock = SRWLOCK_INIT;
float fracturePageTime;

GameplayFrame serverGameplay, clientGameplay;
SRWLOCK frameLock = SRWLOCK_INIT;
bool receivedGameplay;
ULONGLONG receivedAt;
uint32_t simulationFrame;

struct PlayerRespawn {
    NLTransform spawn;
    bool placed, pending, died;
    float remaining;
};

PlayerRespawn respawns[playerLimit];

struct ModeRound {
    NLLeaderboardState* board;
    NLModeState* rules;
    bool finished, encounterRequested, encounteredEnemies, cleared;
    float restartRemaining, encounterDelay;
};

ModeRound roundState;
RoundScore displayedScore;

uint64_t followedAvatar;
uint32_t displayRoots[playerLimit];

struct NLFlowNodeType;
using FlowType = NLFlowNodeType* (*)(uint32_t);
using PinByName = int (*)(NLFlowNodeType*, const char*);
using PinAt = NLDeathPin* (*)(NLFlowNodeType*, unsigned);
using ClearAvatar = void (*)(NLServerSession*, NLEntity*);

using GetScene = void* (*)(NLComponent*);
using Group = int (*)(NLEntity*);
bool (*ownsPhysicsScene)(int role);
int (*physicsLayer)(NLPhysicsController*);
bool (*castCapsule)(void*, float radius, float height, const float* from, const float* to, int layer, int group,
                    NLPhysicsQueryHit* hit);
bool (*sweepGeometry)(const float* direction, float distance, const NLPxCapsule*, const NLPxPose*,
                      const NLPxCapsule*, const NLPxPose*, NLPxSweepHit*, const uint16_t* flags, float inflation);

void (*updateRenderOutputPins)(NLDynamicCollision*);
using BreakEvents = void (*)(NLDynamicCollision*, NLVector*, NLVector*, NLVector*);
BreakEvents syncBreakEvents;
size_t (*bodyCount)(const NLCollisionPackage*);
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

template<typename T>
T& at(size_t rva)
{
    return *(T*)(image + rva);
}

bool pointsToEntry(size_t slot, size_t entry)
{
    return at<const Byte*>(slot) == image + entry;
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

NLEntity* entityForID(uint64_t id)
{
    return (NLEntity*)findObject(globalIDMap(), &id);
}

NLEntity* avatarForSlot(uint64_t owner, int slot)
{
    if (slot == 0)
        return entityForID(owner | playerLayer::jesse);

    return entityForID(owner | playerLayer::guestJesse);
}

NLEntity* serverEntity(uint32_t handle)
{
    using Lookup = NLEntity* (*)(void*, uint32_t);
    void** managers = at<void**>(0xCE0CB8);

    return at<Lookup>(0xCE0CA0)(managers[1], handle);
}

NLComponent* componentWithTable(NLEntity* entity, const Byte* table)
{
    NLComponent** components = (NLComponent**)entity->components.data;

    for (uint32_t i = 0; i < entity->components.count; ++i) {
        if (components[i]->vtable == table)
            return components[i];
    }

    return nullptr;
}

NLTransformComponent* entityTransform(NLEntity* entity)
{
    return (NLTransformComponent*)componentWithTable(entity, coreImage + 0x5D1890);
}

int avatarSlot(uint64_t id)
{
    if (id == (playerLayer::jesse | serverOwner))
        return 0;

    if (id == (playerLayer::guestJesse | serverOwner))
        return 1;

    return -1;
}

NLDamageReceiver* damageReceiver(NLEntity* avatar)
{
    NLComponent* state = componentWithTable(avatar, image + 0xD52238);

    if (state)
        return (NLDamageReceiver*)state->instance;

    return nullptr;
}

void logMessage(const char* message);
const Destination* findDestination(const char* world, const char* episode);

void startModeRound(NLServerSession* session, NLEntity* host, NLEntity* guest)
{
    playerLayer::Mode mode = activeMode.load();

    if (mode == playerLayer::cooperative || roundState.rules)
        return;

    const Byte* rulesTable;

    if (mode == playerLayer::deathmatch)
        rulesTable = coreImage + 0x5A4158;
    else
        rulesTable = coreImage + 0x5A5C68;

    NLLeaderboardState* board = (NLLeaderboardState*)componentWithTable(guest, coreImage + 0x5A47F8);
    NLModeState* rules = (NLModeState*)componentWithTable(guest, rulesTable);

    if (!board || !board->component.instance || !rules || !rules->component.instance)
        return;

    NLServerPlayer* players = (NLServerPlayer*)session->players.data;

    for (int i = 0; i < playerLimit; ++i) {
        int slot = players[i].slot;
        NLServerController* controller = players[i].controller;
        NLEntity* avatar = host;

        if (slot != 0)
            avatar = guest;

        callCoreMethod(0x900F0, board->component.instance, slot);
        callCoreMethod(0x90270, board->component.instance, slot, &players[i].name);
        callCoreMethod(0x90140, board->component.instance, slot, avatar);

        NLServerController** joined = (NLServerController**)rules->players.data;
        uint32_t j = 0;

        while (j < rules->players.count && joined[j] != controller)
            ++j;

        if (j == rules->players.count)
            callCoreMethod(0x80D60, rules, controller);
    }

    const char* startMessage;

    if (mode == playerLayer::deathmatch) {
        ((NLDeathmatchRules*)rules->component.instance)->scores = board->entries;
        startMessage = "Deathmatch started with two players.";
    } else {
        // The shipping sector supplies placed players instead of the cut
        // spawn-archetype flow. Both controllers already have live avatars.
        NLSurvivalRules* survival = (NLSurvivalRules*)rules->component.instance;

        survival->joined = survival->alive = playerLimit;
        survival->started = true;
        startMessage = "Survival started with two players.";
    }

    roundState.board = board;
    roundState.rules = rules;
    roundState.encounterDelay = 3.0f;

    logMessage(startMessage);
}

void placeSurvivalPlayers(NLServerSession* session, const NLTransform& floor)
{
    for (int slot = 0; slot < playerLimit; ++slot) {
        NLServerController* controller = serverController(session, slot);

        if (!controller)
            continue;

        NLEntity* avatar = entityForID(controller->avatarID);

        if (!avatar)
            continue;

        NLTransformComponent* root = entityTransform(avatar);

        if (!root)
            continue;

        NLTransform pose = floor;

        if (slot == 0)
            pose.position[0] += 1.2f;
        else
            pose.position[0] += 2.5f;

        teleport(root, &pose, &pose);
    }
}

void updateSurvivalEncounter(NLServerSession* session, float deltaTime)
{
    ModeRound& round = roundState;

    if (loadedPlayers.load() != (1u << playerLimit) - 1)
        return;
    if (round.encounterDelay > 0) {
        round.encounterDelay -= deltaTime;
        return;
    }

    round.encounterDelay = .5f;

    const Destination* const map = findDestination(worldName, session->episode.string.text);

    if (!map)
        return;

    NLEntity* entity = entityForID(serverOwner | map->encounter);

    if (!entity)
        return;

    NLPreplacedEncounter* encounter = (NLPreplacedEncounter*)componentWithTable(entity, image + 0xD73828);

    if (!encounter || !encounter->component.instance || !encounter->content->characterRefs.count)
        return;

    const NLEncounterCharacterRef* refs = (const NLEncounterCharacterRef*)encounter->content->characterRefs.data;

    if (!round.encounterRequested) {
        NLEncounterSpawner* spawner = (NLEncounterSpawner*)componentWithTable(entity, image + 0xD460D8);

        if (!spawner || !spawner->component.instance)
            return;

        // The Pit's public jump is on its floor; its first turret is on a ledge.
        // In the other arenas the jump is outside the actual fighting area.
        if (map->useEncounterFloor) {
            NLEntity* marker = entityForID(serverOwner | refs[0].id);

            if (!marker)
                return;

            NLTransformComponent* floor = entityTransform(marker);

            if (!floor)
                return;

            placeSurvivalPlayers(session, floor->world);
        }

        if (entity->hideReasons & 4)
            callCoreMethod(0x126CE0, entity, false, 4u, false);

        callStateMethod(0x2D0040, spawner, -1);

        round.encounterRequested = true;
        round.encounterDelay = 1.0f;
    } else if (!round.encounteredEnemies && !encounter->characters.count) {
        // A campaign gate can keep a placed wave hidden. Clear its script
        // hide reason only; streaming still decides which actors exist.
        for (uint32_t i = 0; i < encounter->content->characterRefs.count; ++i) {
            NLEntity* actor = entityForID(serverOwner | refs[i].id);

            if (actor && (actor->hideReasons & 4))
                callCoreMethod(0x126CE0, actor, false, 4u, false);
        }
    }

    if (!round.encounteredEnemies) {
        if (!encounter->active)
            callStateMethod(0x4D2760, encounter, false, true);
        else if (!encounter->characters.count)
            callStateMethod(0x4D3010, encounter);
    }

    if (encounter->active && encounter->characters.count) {
        round.encounteredEnemies = true;
    } else if (round.encounteredEnemies && !encounter->active && !encounter->characters.count && encounter->completeWhenEmpty) {
        round.finished = round.cleared = true;
        round.restartRemaining = 5.0f;
    }
}

void updateModeRound(NLServerSession* session, RoundScore& score, float deltaTime)
{
    if (!roundState.rules || !session)
        return;

    NLLeaderboardState* board = roundState.board;
    NLModeState* rules = roundState.rules;
    void* instance = rules->component.instance;
    bool deathmatch = rules->component.vtable == coreImage + 0x5A4158;
    NLDeathmatchRules* dm = (NLDeathmatchRules*)instance;
    NLSurvivalRules* survival = (NLSurvivalRules*)instance;

    for (int slot = 0; slot < playerLimit; ++slot) {
        PlayerRespawn& player = respawns[slot];

        if (!player.died)
            continue;

        player.died = false;

        NLServerController* controller = serverController(session, slot);

        if (roundState.finished || !controller || !controller->avatarID)
            continue;

        NLEntity* victim = entityForID(controller->avatarID);

        if (!victim)
            continue;

        NLDamageReceiver* receiver = damageReceiver(victim);
        NLEntity* killer = nullptr;

        if (receiver && receiver->lastReport.victim == victim->globalID && receiver->lastReport.dead &&
            receiver->lastReport.applied > 0 && avatarSlot(receiver->lastReport.source) == 1 - slot)
            killer = entityForID(receiver->lastReport.source);

        callCoreMethod(0x8FFF0, board->component.instance, victim, killer, controller);

        if (deathmatch && board->entries[1 - slot].kills < rules->content->killsToWin) {
            // These are placed avatars. The original non-winning branch
            // queues a despawn and requires a connected spawn-archetype pin.
            at<ClearAvatar>(0xCDBA50)(session, victim);
            player.remaining = rules->content->respawnDelay;
            player.pending = true;
            continue;
        }

        if (deathmatch) {
            callCoreMethod(0x81AA0, instance, victim, killer, controller);
        } else {
            callCoreMethod(0x8A800, instance, victim, killer, controller);

            if (survival->alive) {
                // Encounter AI consults the server character manager's primary
                // player even after its controller has lost the dead avatar.
                if (slot == 0) {
                    NLEntity* survivor = entityForID(serverOwner | playerLayer::guestJesse);

                    callStateMethod(registerCharacter, at<NLCharacterManager*>(serverCharacters), survivor, 1);
                }

                continue;
            }

            callCoreMethod(0x8A770, survival);
        }

        roundState.finished = true;

        if (deathmatch)
            roundState.restartRemaining = dm->restartDelay;
        else
            roundState.restartRemaining = survival->restartDelay;

        for (PlayerRespawn& respawn : respawns)
            respawn.pending = false;
    }

    if (!deathmatch && !roundState.finished)
        updateSurvivalEncounter(session, deltaTime);

    if (deathmatch) {
        score.mode = playerLayer::deathmatch;
        score.killLimit = (uint8_t)rules->content->killsToWin;
        score.alive = 0;
    } else {
        score.mode = playerLayer::survival;
        score.killLimit = 0;
        score.alive = (uint8_t)survival->alive;
    }

    if (roundState.cleared)
        score.finished = 2;
    else
        score.finished = roundState.finished;

    for (int slot = 0; slot < playerLimit; ++slot) {
        score.kills[slot] = board->entries[slot].kills;
        score.deaths[slot] = board->entries[slot].deaths;
    }

    if (roundState.finished && roundState.restartRemaining > 0) {
        roundState.restartRemaining -= deltaTime;

        if (roundState.restartRemaining <= 0)
            serverTravel = findDestination(worldName, session->episode.string.text);
    }
}

void onPlayerDied(NLDeathManagerState* manager, NLEntity* avatar)
{
    int slot = avatarSlot(avatar->globalID);

    if (slot < 0 || !respawns[slot].placed) {
        callStateMethod(playerDied, manager, avatar);
        return;
    }

    NLServerController* controller = serverController(manager->session, slot);

    if (controller && controller->avatarID == avatar->globalID) {
        if (roundState.rules) {
            respawns[slot].died = true;
            return;
        }

        respawns[slot].remaining = manager->respawnDelay;
        respawns[slot].pending = true;

        at<ClearAvatar>(0xCDBA50)(manager->session, avatar);
    }
}

void fireRoundWeapon(NLComponent* action, uint32_t shooterHandle, const float* target, float spread, float charge)
{
    if (activeMode != playerLayer::cooperative && (action->globalID >> 62) == 3) {
        NLEntity* shooter = serverEntity(shooterHandle);

        if (shooter && avatarSlot(shooter->globalID) >= 0) {
            NLTargetSelector* selector = (NLTargetSelector*)componentWithTable(shooter, image + 0xD82698);

            if (selector)
                target = selector->aimPosition;
        }
    }

    callStateMethod(0x399480, action, shooterHandle, target, spread, charge);
}

void bindPlayerPins()
{
    NLFlowNodeType* type = at<FlowType>(0xCE0350)(at<uint32_t>(deathTypeIndex));
    int index = at<PinByName>(0xCDF7A8)(type, "m_in_funcPlayerDied");

    if (index >= 0) {
        NLDeathPin* pin = at<PinAt>(0xCDE478)(type, index);

        if (pin->onDeath == (decltype(pin->onDeath))(image + playerDied))
            pin->onDeath = &onPlayerDied;
    }

    if (selectedMode != playerLayer::cooperative) {
        type = at<FlowType>(0xCE0350)(at<uint32_t>(0x1188F68));
        index = at<PinByName>(0xCDF7A8)(type, "m_in_funcTriggerAction");

        if (index >= 0) {
            NLWeaponRayPin* pin = (NLWeaponRayPin*)(at<PinAt>(0xCDE478)(type, index));

            if (pin->fire == (decltype(pin->fire))(image + 0x399480))
                pin->fire = &fireRoundWeapon;
        }
    }
}

void onHudDeath(NLComponent* source)
{
    uint64_t owner = source->owner->globalID & ~serverOwner;
    if (owner != playerLayer::jesse && owner != playerLayer::guestJesse)
        callStateMethod(0x412A00, source);
    // Both placed players' death screens are driven on the client thread by slot.
}

void bindHudDeathPin()
{
    NLFlowNodeType* type = at<FlowType>(0xCE0350)(at<uint32_t>(0x118C728));
    int index = at<PinByName>(0xCDF7A8)(type, "m_in_funcOnDeath");
    if (index >= 0) {
        NLHudDeathPin* pin = (NLHudDeathPin*)at<PinAt>(0xCDE478)(type, index);
        if (pin->showDeath == (decltype(pin->showDeath))(image + 0x412A00))
            pin->showDeath = &onHudDeath;
    }
}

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

void setupLanTimeline(NLTimelineComponent* timeline)
{
    // Both host threads build tracks from the same subtitle resource. Its
    // timed lines are allocated lazily by the first dialogue event.
    static SRWLOCK setupLock = SRWLOCK_INIT;

    AcquireSRWLockExclusive(&setupLock);
    callStateMethod(setupTimeline, timeline);
    ReleaseSRWLockExclusive(&setupLock);
}

NLDynamicCollision* propCollision(NLEntity* prop)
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

bool isSpawnedActor(const NLEntity* actor)
{
    return (actor->flags & 0x46) == 0x44;
}

void collectEnemy(GameplayFrame& frame, NLEntity* actor, bool arena, bool dynamic)
{
    if (!actor || frame.enemyCount == enemyLimit || avatarSlot(actor->globalID) >= 0)
        return;

    uint64_t id = actor->globalID & ~serverOwner;
    for (unsigned i = 0; i < frame.enemyCount; ++i)
        if (frame.enemies[i].id == id)
            return;

    if ((!arena && (actor->hideReasons || !instantiated(actor))) || (dynamic && !actor->archetypeID))
        return;
    NLTransformComponent* root = entityTransform(actor);
    NLCharacterMeshState* mesh = (NLCharacterMeshState*)componentWithTable(actor, coreImage + 0x5C3288);
    if (!root || !mesh || (!arena && !componentWithTable(actor, image + 0xD53110)))
        return;

    EnemyPose& sample = frame.enemies[frame.enemyCount++];
    sample.id = id;
    sample.archetype = actor->archetypeID;
    sample.dynamic = dynamic;
    sample.hidden = (actor->hideReasons & 4) != 0;
    sample.mesh = mesh->resourceID;
    sample.material = mesh->material;
    memcpy(sample.position, root->world.position, sizeof(sample.position));
    memcpy(sample.rotation, root->world.rotation, sizeof(sample.rotation));
}

void collectEnemies(GameplayFrame& frame, NLServerSession* session)
{
    if (roundState.encounterRequested && session) {
        const Destination* map = findDestination(worldName, session->episode.string.text);
        NLEntity* owner = map ? entityForID(serverOwner | map->encounter) : nullptr;
        NLPreplacedEncounter* arena = owner ? (NLPreplacedEncounter*)componentWithTable(owner, image + 0xD73828) : nullptr;
        if (arena) {
            const NLEncounterCharacterRef* refs = (const NLEncounterCharacterRef*)arena->content->characterRefs.data;
            for (unsigned i = 0; i < arena->content->characterRefs.count; ++i)
                collectEnemy(frame, entityForID(serverOwner | refs[i].id), true, false);
            frame.arenaEnemyCount = frame.enemyCount;
        }
    }
    const NLVector& roster = at<NLCharacterManager*>(serverCharacters)->roster;
    NLEntity** actors = (NLEntity**)roster.data;
    // Dynamic characters depend on this frame to exist on a client. Give them
    // precedence over other placed characters that already stream by layer.
    for (bool dynamic : {true, false}) {
        if (!dynamic && frame.score.mode == playerLayer::survival)
            break;
        for (unsigned i = 0; i < roster.count && frame.enemyCount < enemyLimit; ++i)
            if (actors[i] && isSpawnedActor(actors[i]) == dynamic)
                collectEnemy(frame, actors[i], false, dynamic);
    }
}

void trackHeldProps(NLEntity* avatar)
{
    NLLaunchAbility* launch = (NLLaunchAbility*)componentWithTable(avatar, image + 0xCFE830);
    if (launch) {
        NLLaunchObject** objects = (NLLaunchObject**)launch->launchObjects.data;
        for (uint32_t i = 0; i < launch->launchObjects.count; ++i)
            trackHeldProp(objects[i]->propHandle, objects[i]->rigidBodyHandle);
    }

    NLShieldAbility* shield = (NLShieldAbility*)componentWithTable(avatar, image + 0xCFA520);
    if (shield) {
        const NLShieldObject* objects = (const NLShieldObject*)shield->heldObjects.data;
        for (uint32_t i = 0; i < shield->heldObjects.count; ++i)
            trackHeldProp(objects[i].propHandle, objects[i].rigidBodyHandle);
    }
}

void collectWallContacts(PlayerMotion& motion, NLTransformComponent* root, int group)
{
    // Some placed collision bodies exist only on the server. Report nearby
    // blocking planes out to the distance a player can move during replay.
    constexpr float diagonal = 0.70710678f;
    constexpr float directions[][2] = {{1,0}, {diagonal,diagonal}, {0,1}, {-diagonal,diagonal},
                                       {-1,0}, {-diagonal,-diagonal}, {0,-1}, {diagonal,-diagonal}};

    void* scene = at<GetScene>(0xCDC428)(&root->component);

    if (!scene)
        return;

    float from[] = {motion.position[0], motion.position[1] + motion.contactOffset, motion.position[2]};
    float reach = 1.25f + motion.contactOffset;

    for (size_t i = 0; i < _countof(directions); ++i) {
        const float (&direction)[2] = directions[i];
        float to[] = {from[0] + direction[0] * reach, from[1], from[2] + direction[1] * reach};
        NLPhysicsQueryHit hit{};

        if (!castCapsule(scene, motion.radius, motion.height, from, to, motion.layer, group, &hit))
            continue;

        const NLVec3& normal = hit.contactNormal;
        float towards = -(direction[0] * normal.x + direction[1] * normal.z);

        if (towards > 0.05f && fabsf(normal.y) < 0.7f) {
            float clearance = fmaxf(0, hit.fraction * reach - motion.contactOffset) * towards;

            motion.walls[i] = {(int8_t)roundf(normal.x * 127), (int8_t)roundf(normal.z * 127),
                               (uint16_t)(clearance * 1000)};
        }
    }
}

void collectGuestHud(GuestHudState& hud, NLEntity* avatar, const NLGameHealth* health, NLGameInventory* inventory)
{
    NLAbilityResourceState* resource = (NLAbilityResourceState*)componentWithTable(avatar, image + 0xD034B0);

    if (resource) {
        hud.resource.current = resource->normalized * resource->maximum;
        hud.resource.maximum = (int)resource->maximum;
        hud.resource.deficit = resource->deficit;
    }

    hud.health.maxHealth = health->maxHealth;
    hud.health.health = health->normalizedHealth * health->maxHealth;
    hud.health.maxRegen = health->maxRegenFraction * health->maxHealth;
    hud.health.minimumRegen = fmaxf(0, health->model->minimumRegenFraction * health->maxHealth);

    if (hud.health.health != health->maxHealth) {
        if (health->model->criticalHealth)
            hud.health.state = 2;
        else
            hud.health.state = 1;
    }

    NLAbilityReceiver* receiver = (NLAbilityReceiver*)componentWithTable(avatar, image + 0xD814E8);
    hud.health.healing = receiver && receiver->beingHealed;

    NLCharacterManager player{};

    player.primaryHandle = avatar->instanceHandle;
    player.inventory = inventory;
    player.weaponInput = (NLWeaponInputState*)componentWithTable(avatar, image + 0xD91658);

    using BindWeapon = bool (*)(NLHudWeaponModel*, NLCharacterManager*, NLCharacterManager*);
    BindWeapon bindWeapon = (BindWeapon)(image + 0x5A9940);
    NLHudWeaponModel model{};

    if (bindWeapon(&model, &player, &player)) {
        using UpdateWeapon = bool (*)(NLHudWeaponModel*, NLCharacterManager*);
        UpdateWeapon updateWeapon = (UpdateWeapon)(image + 0x5A94F0);

        // Target classification uses the server's full character roster.
        updateWeapon(&model, at<NLCharacterManager*>(serverCharacters));

        hud.weapon = model.weaponData;
        hud.reticle = model.reticle;

        // The roster classifies the campaign Jesse as friendly. For the
        // guest in Deathmatch she is the opposing player.
        if (activeMode == playerLayer::deathmatch && hud.reticle.targetType == 2 &&
            model.targetSelector->hasTarget && model.targetSelector->targetID == (serverOwner | playerLayer::jesse))
            hud.reticle.targetType = 1;

        hud.aiming = player.weaponInput->aiming;
    }
}

void collectGameplay(float deltaTime)
{
    ++simulationFrame;

    GameplayFrame frame{};
    frame.version = gameplayVersion;

    NLServerSession* session = at<NLSessionManager*>(sessionManagerPtr)->server->session;
    updateModeRound(session, frame.score, deltaTime);
    collectEnemies(frame, session);
    collectFracture(frame, deltaTime);

    NLPlayerStatus* campaignStatus = nullptr;
    NLGameInventory* campaignInventory = nullptr;

    for (int slot = 0; slot < playerLimit; ++slot) {
        NLEntity* avatar = avatarForSlot(serverOwner, slot);

        if (!avatar)
            continue;

        NLGameHealth* health = (NLGameHealth*)componentWithTable(avatar, image + 0xD53110);

        if (!health || !health->model || !session)
            continue;

        NLPlayerStatus* status = (NLPlayerStatus*)componentWithTable(avatar, image + 0xD72EF0);

        if (slot == 0) {
            campaignStatus = status;
        } else if (status && campaignStatus) {
            // Level scripts address Player (the campaign Jesse). Share the
            // scripted mode and override, but let each Jesse enter action on her own input.
            if (status->scriptMode != campaignStatus->scriptMode)
                callStateMethod(0x4CE7C0, status, campaignStatus->scriptMode);

            if (status->overrideMode != campaignStatus->overrideMode)
                callStateMethod(0x4CE990, status, campaignStatus->overrideMode, campaignStatus->overrideMode >= 0);
        }

        NLGameServerController* controller = (NLGameServerController*)serverController(session, slot);
        NLTransformComponent* transform = entityTransform(avatar);
        PlayerRespawn& respawn = respawns[slot];

        if (respawn.pending && controller && transform) {
            respawn.remaining -= deltaTime;

            if (respawn.remaining <= 0) {
                respawn.pending = false;
                teleport(transform, &respawn.spawn, &respawn.spawn);
                callStateMethod(setNormalizedHealth, health, 1.0f);

                // Reusing the placed Jesse also reuses her last damage report.
                // An environmental death in the new life has no lethal hit.
                if (NLDamageReceiver* receiver = damageReceiver(avatar))
                    receiver->lastReport.dead = false;

                bindAvatar(&controller->base, &avatar->instanceHandle);
            }
        }

        NLGameInventory* inventory = (NLGameInventory*)componentWithTable(avatar, image + 0xD54C88);

        if (health->dead || respawn.pending)
            frame.healthEffect[slot] = dead;
        else if (health->model->criticalHealth)
            frame.healthEffect[slot] = criticalHealth;
        else if (health->model->lowHealth)
            frame.healthEffect[slot] = lowHealth;
        else
            frame.healthEffect[slot] = healthy;

        if (slot == 0) {
            campaignInventory = inventory;
        } else if (inventory && campaignInventory && (inventory->scriptHolstered != campaignInventory->scriptHolstered ||
                   inventory->skipHolsterTimer != campaignInventory->skipHolsterTimer)) {
            // SetHolstered is addressed to the campaign Player. Apply that
            // script setting; aiming, reloading and shield gates stay local.
            callStateMethod(0x358270, inventory, campaignInventory->scriptHolstered, campaignInventory->skipHolsterTimer);
        }

        if (inventory && inventory->equippedID) {
            NLEntity* weapon = entityForID(inventory->equippedID);

            if (weapon)
                frame.equipment[slot] = {weapon->globalID & ~serverOwner, weapon->archetypeID};
        }

        if (slot == 1)
            collectGuestHud(frame.guestHud, avatar, health, inventory);

        NLCharacterControllerState* state = (NLCharacterControllerState*)componentWithTable(avatar, coreImage + 0x5AEA18);
        NLPhysicsController* body = nullptr;

        if (state && state->component.instance) {
            NLCharacterController* physical = (NLCharacterController*)state->component.instance;
            body = physical->physics;
        }

        if (controller && controller->base.avatarID == avatar->globalID && transform && !transform->parentHandle &&
            body && body->capsule && !health->dead) {
            PlayerMotion& motion = frame.players[slot];

            motion.inputFrame = controller->input.frameIndex;
            memcpy(motion.position, transform->world.position, sizeof(motion.position));
            memcpy(motion.rotation, transform->world.rotation, sizeof(motion.rotation));
            motion.teleport = transform->teleportSequence;

            memcpy(motion.velocity, body->velocity, sizeof(motion.velocity));
            motion.supported = state->supported;
            motion.alive = 1;

            motion.radius = body->shape->radius;
            motion.height = body->shape->height;
            motion.contactOffset = body->capsule->methods->getContactOffset(body->capsule);
            motion.layer = (uint8_t)physicsLayer(body);

            collectWallContacts(motion, transform, body->group);
        }

        trackHeldProps(avatar);
    }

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
        NLTransform pose;

        getPivot(package, &pose, tracked.body);
        memcpy(sample.position, pose.position, sizeof(sample.position));
        memcpy(sample.rotation, pose.rotation, sizeof(sample.rotation));

        getPackageRoot(package, &pose, 1.0f);
        memcpy(sample.rootPosition, pose.position, sizeof(sample.rootPosition));
        memcpy(sample.rootRotation, pose.rotation, sizeof(sample.rootRotation));
    }

    AcquireSRWLockExclusive(&frameLock);
    const NLHUDHealth& previousHealth = serverGameplay.guestHud.health;

    if (previousHealth.health != frame.guestHud.health.health)
        frame.guestHud.health.visibilityTimer = at<float>(0x1195A80);
    else
        frame.guestHud.health.visibilityTimer = fmaxf(0, previousHealth.visibilityTimer - deltaTime);

    serverGameplay = frame;
    ReleaseSRWLockExclusive(&frameLock);
}

size_t gameplaySize(const GameplayFrame& frame)
{
    return offsetof(GameplayFrame, props) + frame.propCount * sizeof(PropPose) +
           frame.enemyCount * sizeof(EnemyPose) + frame.fracture.count * sizeof(BoneMatrix);
}

void buildGameplayDelta(NLWorldFacade* facade, unsigned from, unsigned to, NLStream* packet, int role,
                        const NLManagerMask* enabled, const NLManagerMask* initial)
{
    // Manager indices can be reused after sector travel. Resolve the episode
    // at serialization time: a bit left by an old layer can otherwise enable
    // 114,488 Research scenery objects in a single reliable frame.
    NLManagerMask layers = *enabled;

    for (unsigned id = 0; id < _countof(facade->managers); ++id) {
        const uint64_t bit = 1ULL << (id % 64);
        NLStreamingManager* manager = facade->managers[id];

        if ((layers.bits[id / 64] & bit) && manager && manager->vtable == netImage + streamingManagerVtable &&
            (manager->streamingUnit & 0x3fff) == 0x88)
            layers.bits[id / 64] &= ~bit;
    }

    buildDelta(facade, from, to, packet, role, &layers, initial);

    AcquireSRWLockShared(&frameLock);
    GameplayFrame frame = serverGameplay;
    ReleaseSRWLockShared(&frameLock);

    frame.frame = to;
    size_t size = gameplaySize(frame);
    FrameFooter footer{(uint32_t)size, frameMagic};
    size_t used = packet->cursor - packet->data;

    if (frame.version && used <= packet->capacity && size + sizeof(footer) <= packet->capacity - used) {
        size_t prefix = offsetof(GameplayFrame, props) + frame.propCount * sizeof(PropPose);
        size_t enemies = frame.enemyCount * sizeof(EnemyPose);
        memcpy(packet->cursor, &frame, prefix);
        memcpy(packet->cursor + prefix, frame.enemies, enemies);
        memcpy(packet->cursor + prefix + enemies, frame.bones, frame.fracture.count * sizeof(BoneMatrix));
        memcpy(packet->cursor + size, &footer, sizeof(footer));
        packet->cursor += size + sizeof(footer);
    }
}

bool applyGameplayDelta(NLWorldFacade* facade, unsigned from, unsigned to, unsigned inputFrame, NLStream* packet, int role)
{
    if (!applyDelta(facade, from, to, inputFrame, packet, role))
        return false;

    size_t length = packet->written;

    if (!length)
        length = packet->capacity;

    if (length > packet->capacity || length < sizeof(FrameFooter) + offsetof(GameplayFrame, props))
        return true;

    FrameFooter footer;

    memcpy(&footer, packet->data + length - sizeof(footer), sizeof(footer));

    if (footer.magic != frameMagic || footer.size < offsetof(GameplayFrame, props) ||
        footer.size > sizeof(GameplayFrame) || footer.size > length - sizeof(footer))
        return true;

    GameplayFrame frame{};

    const Byte* data = packet->data + length - sizeof(footer) - footer.size;
    memcpy(&frame, data, offsetof(GameplayFrame, props));

    if (frame.frame != to || frame.version != gameplayVersion || frame.propCount > propLimit ||
        frame.healthEffect[0] > dead || frame.healthEffect[1] > dead ||
        frame.enemyCount > enemyLimit || frame.arenaEnemyCount > frame.enemyCount || frame.fracture.count > bonesPerPage ||
        frame.fracture.first % bonesPerPage || frame.fracture.first + frame.fracture.count > frame.fracture.total ||
        (!frame.fracture.visible && frame.fracture.total) ||
        frame.fracture.subMesh > 1 || frame.fracture.visible > 1 || footer.size != gameplaySize(frame))
        return true;

    data += offsetof(GameplayFrame, props);
    memcpy(frame.props, data, frame.propCount * sizeof(PropPose));
    data += frame.propCount * sizeof(PropPose);
    memcpy(frame.enemies, data, frame.enemyCount * sizeof(EnemyPose));
    data += frame.enemyCount * sizeof(EnemyPose);
    memcpy(frame.bones, data, frame.fracture.count * sizeof(BoneMatrix));

    AcquireSRWLockExclusive(&frameLock);

    if (!receivedGameplay || (int32_t)(to - clientGameplay.frame) > 0) {
        clientGameplay = frame;
        receivedAt = GetTickCount64();
        receivedGameplay = true;
    }

    ReleaseSRWLockExclusive(&frameLock);

    return true;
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

    for (uint32_t i = 0; i < archetype->components.count; ++i) {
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

bool validPosition(const float* p)
{
    return fabsf(p[0]) < 100000 && fabsf(p[1]) < 100000 && fabsf(p[2]) < 100000;
}

bool loadedWeaponArchetype(uint64_t id)
{
    if ((id & (serverOwner | 0x3fff)) != 0x4D)
        return false;

    NLArchetype* definition = (NLArchetype*)findObject(globalIDMap(), &id);

    if (definition) {
        void*** parts = (void***)definition->components.data;

        for (uint32_t i = 0; i < definition->components.count; ++i) {
            if (*parts[i] == image + 0xDC0A50) // content::GameWeaponComponent
                return true;
        }
    }

    return false;
}

void applyEquippedWeapons(const GameplayFrame& frame)
{
    for (int slot = 0; slot < playerLimit; ++slot) {
        const EquippedWeapon& equipped = frame.equipment[slot];
        NLEntity* avatar = avatarForSlot(clientOwner, slot);
        NLGameInventory* inv = nullptr;

        if (avatar)
            inv = (NLGameInventory*)componentWithTable(avatar, image + 0xD54C88);

        uint64_t id = equipped.id | clientOwner;

        if (!inv || (equipped.id & (serverOwner | 0x3fff)) != 0x9C || inv->equippedID != id)
            id = 0;

        uint64_t& spawned = spawnedWeapons[slot];

        if (spawned && spawned != id) {
            if (entityForID(spawned))
                despawnProp(clientSpawner(1), &spawned);

            spawned = 0;
        }

        if (!id)
            continue;

        NLEntity* weapon = entityForID(id);

        if (!weapon && loadedWeaponArchetype(equipped.archetype)) {
            spawnProp(clientSpawner(1), &id, &equipped.archetype);
            weapon = entityForID(id);

            if (weapon)
                spawned = id;
        }

        if (weapon && weapon->archetypeID == equipped.archetype) {
            NLItemState* item = (NLItemState*)componentWithTable(weapon, coreImage + 0x5C0588);

            if (item && item->holder != avatar->instanceHandle)
                setItemHolder(item, avatar->instanceHandle);

            if (item && !item->equipped)
                equipItem(item);
        }
    }
}

bool validRotation(const float* q)
{
    float norm = q[0]*q[0] + q[1]*q[1] + q[2]*q[2] + q[3]*q[3];

    return norm > 0.98f && norm < 1.02f;
}

bool propOrActorID(uint64_t id)
{
    return (id & (serverOwner | 0x3fff)) == 0x9C && id != playerLayer::jesse && id != playerLayer::guestJesse;
}

template<size_t N, typename Sample>
void removeMissingReplicas(uint64_t (&spawned)[N], const Sample* samples, unsigned count)
{
    for (uint64_t& id : spawned) {
        if (!id)
            continue;
        unsigned i = 0;
        while (i < count && (samples[i].id | clientOwner) != id)
            ++i;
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
        for (unsigned i = 0; i < bones.count; ++i) {
            uint16_t bone = bones.indices[i];
            if (bone != UINT16_MAX && bone >= count)
                count = bone + 1;
        }
        if (sample.total != count)
            return;
        for (unsigned i = 0; i < sample.count; ++i)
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

bool loadedEnemyArchetype(uint64_t id)
{
    if ((id & (serverOwner | 0x3fff)) != 0x4D)
        return false;
    NLArchetype* definition = (NLArchetype*)findObject(globalIDMap(), &id);
    if (!definition)
        return false;
    bool mesh = false, character = false, health = false;
    void*** parts = (void***)definition->components.data;
    for (unsigned i = 0; i < definition->components.count; ++i) {
        mesh |= *parts[i] == image + 0xDB3268;
        character |= *parts[i] == image + 0xDB97C8;
        health |= *parts[i] == image + 0xDC1A88;
    }
    return mesh && character && health;
}

bool isMeshResource(uint64_t id)
{
    using Lookup = const void* (*)(void*, uint64_t);
    struct Resources { void* reserved; void* database; };
    Resources* manager = *at<Resources**>(0xCDE7A8);
    const void* asset = at<Lookup>(0xCDFE40)(manager->database, id);
    return asset && streamedResourceType(asset) == *(void**)(coreImage + 0x58D2F0);
}

void applyEnemies(const GameplayFrame& frame)
{
    EnemyModels models{};
    removeMissingReplicas(spawnedEnemies, frame.enemies, frame.enemyCount);
    for (unsigned i = 0; i < frame.enemyCount; ++i) {
        const EnemyPose& sample = frame.enemies[i];
        if (!propOrActorID(sample.id) || sample.hidden > 1 || sample.dynamic > 1 ||
            !validPosition(sample.position) || !validRotation(sample.rotation))
            continue;
        uint64_t id = sample.id | clientOwner;
        NLEntity* actor = entityForID(id);
        if (!actor && sample.dynamic && !sample.hidden && loadedEnemyArchetype(sample.archetype))
            actor = spawnReplica(spawnedEnemies, id, sample.archetype);
        if (!actor || actor->archetypeID != sample.archetype || (sample.dynamic && !isSpawnedActor(actor))) {
            ++models.missing;
            continue;
        }
        // The level's placed Hiss have meshes on the client; GameHealth and
        // CharacterInfo are server components and cannot identify those copies.
        NLCharacterMeshState* mesh = (NLCharacterMeshState*)componentWithTable(actor, coreImage + 0x5C3288);
        if (!mesh || (i >= frame.arenaEnemyCount && !componentWithTable(actor, coreImage + animStateVtable) &&
                      !loadedEnemyArchetype(actor->archetypeID))) {
            ++models.waiting;
            continue;
        }
        if (sample.dynamic) {
            NLTransformComponent* root = entityTransform(actor);
            if (root && !root->parentHandle) {
                NLTransform pose = root->world;
                memcpy(pose.position, sample.position, sizeof(sample.position));
                memcpy(pose.rotation, sample.rotation, sizeof(sample.rotation));
                setPreviousWorldTransform(root, &root->world);
                setWorldTransform(root, &pose);
            }
            // networkSpawn leaves the new client character hidden (0x1000).
            // Its usual initial state is on the excluded spawned-object manager.
            if (!sample.hidden && (actor->hideReasons & 0x1000))
                callCoreMethod(0x126CE0, actor, false, 0x1000u, false);
        }
        if (!!(actor->hideReasons & 4) != !!sample.hidden)
            callCoreMethod(0x126CE0, actor, sample.hidden != 0, 4u, false);
        if (actor->hideReasons) {
            ++models.hidden;
            continue;
        }

        NLCharacterMeshInstance* instance = (NLCharacterMeshInstance*)mesh->component.instance;
        if (instance && mesh->clientMesh && instantiated(actor)) {
            if (!instance->resource && sample.mesh && isMeshResource(sample.mesh)) {
                mesh->resourceID = sample.mesh;
                mesh->material = sample.material;
                callCoreMethod(0x14F370, instance);
            } else if (instance->resource && sample.mesh && mesh->resourceID != sample.mesh && isMeshResource(sample.mesh)) {
                callCoreMethod(0x14EF90, mesh, sample.mesh, sample.material);
            }
            if (!instance->renderObject && instance->resource && readyResource(instance->resource))
                callCoreMethod(0x14F420, instance);
        }
        if (instance && instance->renderObject && !mesh->invisibleReasons)
            ++models.rendered;
        else
            ++models.waiting;
    }
    if (frame.score.mode == playerLayer::survival && memcmp(&models, &lastModels, sizeof(models)) != 0) {
        char text[144];
        sprintf_s(text, "Survival enemy models: %u rendered, %u hidden, %u waiting for meshes, %u entities missing.",
                  models.rendered, models.hidden, models.waiting, models.missing);
        logMessage(text);
        lastModels = models;
    }
}

void applyPropPoses(const GameplayFrame& frame)
{
    removeMissingReplicas(spawnedProps, frame.props, frame.propCount);
    for (unsigned i = 0; i < frame.propCount; ++i) {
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
        NLCollisionPackage* package = nullptr;

        if (collision)
            package = collision->package;

        if (NLTransformComponent* root = entityTransform(prop)) {
            NLTransform pose{};
            memcpy(pose.rotation, sample.rootRotation, sizeof(sample.rootRotation));

            memcpy(pose.position, sample.rootPosition, sizeof(sample.rootPosition));

            setWorldTransform(root, &pose);

            if (collision && !package) {
                // A render-only prop has no physics tick to refresh the mesh's
                // input. Its render pin interpolates both root transforms.
                setPreviousWorldTransform(root, &pose);
                renderProp(collision);
            }
        }

        if (package && (unsigned)sample.body < bodyCount(package)) {
            NLTransform pose{};
            memcpy(pose.rotation, sample.rotation, sizeof(sample.rotation));
            memcpy(pose.position, sample.position, sizeof(sample.position));

            setPivot(package, sample.body, &pose);
        }
    }
}

template<typename T>
T exported(HMODULE module, const char* name)
{
    return (T)GetProcAddress(module, name);
}

void logMessage(const char* message)
{
    SYSTEMTIME now;
    GetLocalTime(&now);

    char line[256];
    sprintf_s(line, "%02u:%02u:%02u [pid %lu] %s\r\n",
              now.wHour, now.wMinute, now.wSecond, GetCurrentProcessId(), message);

    OutputDebugStringA(line);

    const wchar_t* logPath = L"ControlMultiplayer-join.log";

    if (hosting)
        logPath = L"ControlMultiplayer-host.log";

    HANDLE file = CreateFileW(logPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

    if (file != INVALID_HANDLE_VALUE) {
        DWORD written;

        WriteFile(file, line, (DWORD)strlen(line), &written, nullptr);
        CloseHandle(file);
    }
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

NLNamedMutex* createProfileMutex(NLNamedMutex* result, const NLLevelName*, bool owned)
{
    // Let one host and one guest run on the same PC.
    NLStartupOptions* options = at<NLStartupOptions*>(startupOptionsPtr);

    if (options) {
        options->forceWindowed = true;
        options->resizable = true;
        options->skipToMenu = true;
        options->alwaysInFocus = true;
    }

    if (hosting)
        return namedMutex(result, "Control-CSRM-LH", owned);

    return namedMutex(result, "Control-CSRM-LJ", owned);
}

void processCappedWindowEvents(NLGameWindow* window)
{
    // Both the startup loop and the main loop pump events once per frame.
    // Sleep before sampling input, including while the other window has focus.
    static LONGLONG nextFrame;
    LARGE_INTEGER now;

    QueryPerformanceCounter(&now);

    if (now.QuadPart > nextFrame)
        nextFrame = now.QuadPart;

    while (now.QuadPart < nextFrame) {
        LONGLONG remaining = nextFrame - now.QuadPart;
        LARGE_INTEGER due;
        due.QuadPart = -(remaining * 10000000 / counterFrequency.QuadPart + 1);

        if (!frameTimer || !SetWaitableTimer(frameTimer, &due, 0, nullptr, nullptr, FALSE) ||
            WaitForSingleObject(frameTimer, INFINITE) != WAIT_OBJECT_0)
            Sleep((DWORD)((-due.QuadPart + 9999) / 10000));

        QueryPerformanceCounter(&now);
    }

    nextFrame += frameTicks;
    processWindowEvents(window);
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

int identifyLoadingPlayer(const void* context)
{
    int slot = rpcCallerIndex(context);
    // Both clients send notifyClientLevelLoadingComplete, including on a
    // round restart. Retail only advances server program flow for slot zero.
    if (_ReturnAddress() == coreImage + 0x19E4DB && (unsigned)slot < playerLimit) {
        unsigned prior = loadedPlayers.fetch_or(1u << slot);
        if (!(prior & (1u << slot))) {
            char text[80];
            sprintf_s(text, "LAN slot %d finished loading the level.", slot);
            logMessage(text);
        }
    }
    return slot;
}

NLFileArchive* openPlayerLayer(NLFileArchive* archive, NLBaseFile* file, int endianness)
{
    NLFileMethods* methods = file->methods;
    size_t size = methods->size(file);

    if (size == playerLayer::retailSize) {
        playerLayer::Bytes original(size);

        methods->seek(file, 0, 1);
        methods->read(file, original.data(), size);

        playerLayer::Bytes layer = playerLayer::addGuest(original, activeMode);

        if (!layer.empty()) {
            // BufferedMemoryFile takes a copy. Give the read-only archive
            // ownership of it so unloading this layer releases both together.
            NLBufferedMemoryFile* buffer = (NLBufferedMemoryFile*)allocateGameMemory(sizeof(NLBufferedMemoryFile), 16);

            if (buffer) {
                makeMemoryFile(buffer, (const char*)layer.data(), layer.size());
                openArchive(archive, &buffer->base, endianness);
                archive->borrowsFile = false;

                logMessage("Loaded the shared layer with a second player entity.");

                return archive;
            }
        }
    }

    return openArchive(archive, file, endianness);
}

void selectPlayerAvatars(NLServerSession* session)
{
    // The normal tag scan returns eligible entities in hash iteration order.
    // Give the original campaign entity to slot 0 on every level launch.
    uint64_t hostID = playerLayer::jesse | serverOwner;
    uint64_t guestID = playerLayer::guestJesse | serverOwner;

    NLGlobalIDMap* map = globalIDMap();
    NLEntity* host = (NLEntity*)findObject(map, &hostID);
    NLEntity* guest = (NLEntity*)findObject(map, &guestID);

    NLServerController* first = serverController(session, 0);
    NLServerController* second = serverController(session, 1);

    if (host && guest && first && second && serverPlayerCount(session) == 2) {
        // The native streaming manager reserves four extra entity sources.
        // Its normal primary position remains the host; the guest keeps her
        // own layers active when she leaves the host's streaming radius.
        if (NLStreamingPositions* streaming = at<NLStreamingPositions*>(serverPositions)) {
            while (_InterlockedExchange8(&streaming->sourcesLock, 1))
                YieldProcessor();

            NLVector& sources = streaming->sourceEntities;
            uint64_t* ids = (uint64_t*)sources.data;
            uint32_t i = 0;

            while (i < sources.count && ids[i] != guestID)
                ++i;

            bool added = i == sources.count && i < sources.capacity && i < 4;

            if (added)
                ids[sources.count++] = guestID;

            _InterlockedExchange8(&streaming->sourcesLock, 0);

            if (added)
                at<void (*)(void*)>(0xCDE5E0)(&streaming->networkStateVtable);
        }

        NLEntity* avatars[] = {host, guest};

        for (int slot = 0; slot < playerLimit; ++slot) {
            if (!respawns[slot].placed) {
                if (NLTransformComponent* root = entityTransform(avatars[slot])) {
                    respawns[slot].spawn = root->world;
                    respawns[slot].placed = true;
                }
            }
        }

        if (NLCharacterManager* characters = at<NLCharacterManager*>(serverCharacters))
            callStateMethod(registerCharacter, characters, host, 1);

        bindAvatar(first, &host->instanceHandle);
        bindAvatar(second, &guest->instanceHandle);

        startModeRound(session, host, guest);
        logMessage("Bound separate server avatars to LAN slots 0 and 1.");
    } else {
        selectAvatars(session);
    }
}

void setLanEntityPrediction(NLEntity* entity, bool enabled)
{
    setAvatarPrediction(entity, enabled);

    if (!enabled || (entity->globalID != (playerLayer::jesse | clientOwner) &&
                     entity->globalID != (playerLayer::guestJesse | clientOwner)))
        return;

    // Keep native input prediction. The server drives the animation mixer;
    // the render tick drives the root from the latest acknowledged movement.
    NLMultiplayerClient* transport = (NLMultiplayerClient*)(at<NLSessionManager*>(sessionManagerPtr)->client->transport);
    NLVector& predicted = transport->stateFacade.predictedComponents;
    uint32_t* ids = (uint32_t*)predicted.data;
    NLComponent** components = (NLComponent**)entity->components.data;

    for (uint32_t i = 0; i < entity->components.count; ++i) {
        NLComponent* component = components[i];

        if (component->vtable != coreImage + animStateVtable && component->vtable != coreImage + 0x5D1890)
            continue;

        using Prediction = void (*)(NLComponent*, bool);
        ((Prediction*)component->vtable)[71](component, false);

        for (uint32_t j = 0; j < predicted.count; ++j) {
            if (ids[j] == component->networkID) {
                memmove(ids + j, ids + j + 1, (--predicted.count - j) * sizeof(*ids));
                break;
            }
        }
    }
}

void readServerInput(NLGameServerController* controller, void* buffer)
{
    callStateMethod(serverReadInput, controller, buffer);

    NLCharacterInputFrame* frame = controller->publishedInput;

    if (!frame || !controller->base.avatarID)
        return;

    NLEntity* avatar = (NLEntity*)findObject(globalIDMap(), &controller->base.avatarID);

    if (!avatar)
        return;

    NLTargetSelector* selector = (NLTargetSelector*)componentWithTable(avatar, image + 0xD82698);

    if (!selector)
        return;

    // Northlight's input quaternion is wxyz; its SIMD transform is xyzw.
    // Only the camera presentation pass does this in the campaign, and it
    // only visits the server character manager's primary player.
    const float* q = frame->cameraRotation;

    if (!validRotation(q) || !validPosition(frame->cameraPosition))
        return;

    selector->camera = {{q[1], q[2], q[3], q[0]},
                        {frame->cameraPosition[0], frame->cameraPosition[1], frame->cameraPosition[2], 0}};

    callStateMethod(updateTarget, selector);
}

void placeAtJumpPoint(NLTransformComponent* component, const NLTransform* previous, const NLTransform* next)
{
    if (_ReturnAddress() == image + jumpPointTeleportReturn) {
        NLEntity* const owner = component->component.owner;
        NLTransform from = *previous, to = *next;

        if ((owner->globalID & ~serverOwner) == playerLayer::guestJesse) {
            from.position[0] -= 0.85f;
            to.position[0] -= 0.85f;
            from.position[2] -= 1.0f;
            to.position[2] -= 1.0f;
        }

        int slot = avatarSlot(owner->globalID);

        if (slot >= 0) {
            respawns[slot].spawn = to;
            respawns[slot].placed = true;
        }

        teleport(component, &from, &to);
        return;
    }

    teleport(component, previous, next);
}

const char* jumpPointForMode(const Destination& map)
{
    if (activeMode == playerLayer::survival)
        return map.survivalJump;

    return map.jumpPoint;
}

void loadSector(LoadEpisode load, void* session, const Destination* map)
{
    NLString64 names[2]{};
    const char* text[] = {map->episode, jumpPointForMode(*map)};

    for (int i = 0; i < 2; ++i) {
        strcpy_s(names[i].storage, text[i]);
        names[i].string = {names[i].storage, names[i].storage, 64, 64, (uint32_t)strlen(text[i])};
    }

    load(session, names[0], names[1], false);
}

void finishServerAIFrame(NLBonsaiManager* manager, float deltaTime)
{
    // The single-player server waits for this job before its next simulation
    // step. The multiplayer step omits the wait, so every pre-physics update
    // overwrites a live job handle until the 1024-entry pool is exhausted.
    updateEndOfFrame(manager, deltaTime);
    waitForAIJobs(manager);

    if (at<NLCharacterManager*>(serverCharacters)) {
        collectGameplay(deltaTime);

        if (const Destination* const map = serverTravel.exchange(nullptr)) {
            NLServerSession* session = at<NLSessionManager*>(sessionManagerPtr)->server->session;

            if (session && serverPlayerCount(session) == playerLimit) {
                at<NLString* (*)(NLString*, const char*)>(0xCE0320)(&session->episode.string, map->episode);
                loadSector(serverLoadEpisode, session, map);
            }
        }
    }
}

void createGuestWorldBaseline(NLWorldFacade* facade, int role)
{
    createWorldBaseline(facade, role);

    if (role != 1 || !loadingLanWorld)
        return;

    // Streaming units announce themselves when bound. The world manager
    // (episode layers) is created after the lobby handshake and never sends
    // that notification. Announce it only after its local baseline exists.
    NLMultiplayerClient* client = CONTAINING_RECORD(facade, NLMultiplayerClient, stateFacade);

    if (client->vtable == image + multiplayerClientVtable)
        sendManagerReady(client->networkClient, 1);
}

bool allowBackgroundWindow(const void* condition)
{
    const void* caller = _ReturnAddress();

    if (caller == coreImage + windowFocusCheck || caller == coreImage + windowMinimizeCheck)
        return true;

    return ((GameCondition)(image + developerMode))(condition);
}

bool ownsGuestScene(int role)
{
    // Retail aliases the two physics scenes and expects the in-process server
    // to load the StaticObject collision packages. A standalone guest has no
    // server. Load the packaged fixed geometry with its normal client lifetime.
    return (role == 1 && _ReturnAddress() == image + 0x531BA9) || ownsPhysicsScene(role);
}

void dispatchClientAction(NLGameClient* client, const uint32_t* action)
{
    // Both the window and the platform send ActionPLMConstrained on focus
    // loss. In-game it sends a session-wide pause RPC, even from a guest.
    if (action != &at<uint32_t>(focusLost))
        sendClientAction(client, action);
}

void initializeGuestOutfit(NLOutfitState* outfit)
{
    // The host's outfit initializer seeds the list from the packaged asset.
    // Without its default entry the guest never requests Jesse's mesh or
    // skeleton. Let the original initializer and streamer apply that outfit.
    NLOutfitContent* content = outfit->content;

    if (loadingLanWorld && (outfit->component.globalID >> 62) == 2 &&
        !outfit->outfits.count && content && content->outfits.count) {
        const NLOutfitDefinition* const first = (const NLOutfitDefinition*)content->outfits.data;
        using Append = NLOutfitEntry* (*)(NLVector* list, const int* id, const int* status);

        ((Append)(image + appendOutfit))(&outfit->outfits, &first->entry.id, &first->entry.status);
    }

    callStateMethod(outfitInit, outfit);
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

const Destination* findDestination(const char* world, const char* episode)
{
    if (strcmp(world, worldName) == 0) {
        for (const Destination& map : destinations) {
            if (strcmp(map.episode, episode) == 0)
                return &map;
        }
    }

    return nullptr;
}

bool validAddress(const char* text)
{
    IN_ADDR ip{};

    return text && InetPtonA(AF_INET, text, &ip) == 1 && ip.S_un.S_un_b.s_b1 > 0 && ip.S_un.S_un_b.s_b1 < 224;
}

bool prepareMenu(HMODULE plugin)
{
    HRSRC resource = FindResourceW(plugin, MAKEINTRESOURCEW(101), MAKEINTRESOURCEW(10));

    if (!resource)
        return false;

    const char* const html = (const char*)LockResource(LoadResource(plugin, resource));

    if (!html)
        return false;

    setupHtml.assign(html, SizeofResource(plugin, resource));
    lobbyHtml = setupHtml;

    constexpr char marker[] = "/*CSRM_CONFIG*/ {}";
    size_t index = setupHtml.find(marker);

    if (index == std::string::npos)
        return false;

    // All interpolated strings are from the table above or a validated IPv4.
    std::string config;

    if (hosting)
        config = "{host:true";
    else
        config = "{host:false";

    if (autoStart)
        config += ",autoStart:true";
    else
        config += ",autoStart:false";

    config.append(",address:'").append(address);
    config.append("',world:'").append(worldName);
    config += "',maps:[";

    for (const Destination& map : destinations) {
        config.append("{episode:\"").append(map.episode);
        config.append("\",label:\"").append(map.label);
        config.append("\",spawn:\"").append(map.spawn);
        config.append("\",arena:\"").append(map.arena);
        config += "\"},";
    }

    config += "],lobby:";
    setupHtml.replace(index, sizeof(marker) - 1, config + "false}");
    lobbyHtml.replace(index, sizeof(marker) - 1, config + "true}");

    if (hosting) {
        travelControls = "<aside style='position:absolute;right:8%;top:10%;z-index:100;color:white;font:2.4vh Arial'>"
            "<style>#lan-sectors button,#lan-travel{background:#242424;color:white;border:1px solid #aaa;"
            "padding:.7em 1em;font:inherit;cursor:pointer}#lan-sectors button:hover,#lan-travel:hover{background:#71352f}</style>"
            "<button id='lan-travel' onclick=\"var p=document.getElementById('lan-sectors');"
            "if (p.style.display === 'none') p.style.display = 'block'; "
            "else p.style.display = 'none';\">Change sector</button>"
            "<div id='lan-sectors' style='display:none;background:#232323;padding:1em'>Travel together to:";

        for (const Destination& map : destinations) {
            travelControls += "<p><button onclick=\"engine.trigger('OnLevelSelected','gameworld','";
            travelControls += map.episode;
            travelControls += "','');engine.trigger('OnResumeClicked')\">";
            travelControls += map.label;
            travelControls += "</button></p>";
        }

        travelControls += "</div></aside>";
    }

    return true;
}

bool appendPageControls(NLResourceHandler* handler, std::string& document, const char* path, const char* controls)
{
    NLPageResource** resources = (NLPageResource**)handler->pageResources.data;

    for (uint32_t i = 0; i < handler->pageResources.count; ++i) {
        NLPageResource* resource = resources[i];
        NLPageResourceEntry* files = (NLPageResourceEntry*)resource->files.data;

        for (uint32_t j = 0; resource->data && j < resource->files.count; ++j) {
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

void readMenuResource(NLResourceHandler* handler, NLUIGTRequest* request, NLUIGTResponse* response)
{
    const char* url = request->methods->url(request);
    const std::string* html = nullptr;
    std::string packagedPage;

    if (strcmp(url, "coui://base/uiresources/p7/menu.html") == 0) {
        if (mainMenuDocument)
            html = &setupHtml;
        else if (hosting && appendPageControls(handler, packagedPage, "uiresources/p7/menu.html", travelControls.c_str()))
            html = &packagedPage;
    } else if (lobbyDocument && strcmp(url, "coui://base/uiresources/p7/index.html") == 0) {
        html = &lobbyHtml;
    } else if (activeMode != playerLayer::cooperative && strcmp(url, "coui://base/uiresources/p7/hud.html") == 0) {
        constexpr char score[] =
            "<aside id='lan-score' style='position:absolute;top:3%;right:3%;z-index:100;color:white;"
            "background:rgba(20,20,20,.75);padding:.5em 1em;font:2.5vh Arial;display:none'></aside>"
            "<script>engine.on('CSRMScore',function(text){var score=document.getElementById('lan-score');"
            "score.textContent=text;score.style.display='block';});</script>";

        if (appendPageControls(handler, packagedPage, "uiresources/p7/hud.html", score))
            html = &packagedPage;
    }

    if (!html) {
        readResource(handler, request, response);
        return;
    }

    NLUIGTResponseMethods* methods = response->methods;

    methods->status(response, 200);
    methods->length(response, html->size());
    methods->write(response, html->data(), html->size());
    methods->finish(response);
    methods->release(response);

    if (html == &setupHtml)
        logMessage("Opened the LAN setup menu.");
    else if (html == &lobbyHtml)
        logMessage("Opened the LAN lobby menu.");
}

void loadLanPage(NLPage* page)
{
    // The LAN launch skips the splash state immediately. Opening its view
    // and cancelling its shared scripts can leave the stock pause page blank.
    NLStartupOptions* const options = at<NLStartupOptions*>(startupOptionsPtr);

    if (page->vtable == image + splashPageVtable && options && options->skipToMenu)
        return;

    loadPage(page);
}

void hostPressed(NLPage*)
{
    if (hosting)
        connectPressed = true;
}

void joinPressed(NLPage*, const NLString64* ip)
{
    if (!hosting && ip->string.length < sizeof(address) && validAddress(ip->string.text)) {
        strcpy_s(address, ip->string.text);
        connectPressed = true;
    }
}

void mapPressed(NLPage*, const NLLevelName* world, const NLLevelName* episode)
{
    const Destination* const map = findDestination(world->string.text, episode->string.text);

    if (hosting && map && map != selected) {
        selected = map;
        selectionRequested = false;
        startPressed = autoStart;
    }
}

void startLevelPressed(NLPage*)
{
    if (hosting)
        startPressed = true;
}

void modePressed(NLPage*, Byte mode)
{
    if (hosting && mode >= playerLayer::cooperative && mode <= playerLayer::survival && mode != selectedMode) {
        selectedMode = (playerLayer::Mode)mode;
        selectionRequested = false;
        startPressed = autoStart;
    }
}

void travelPressed(NLPage*, const NLString64* world, const NLString64* episode, const NLString64*)
{
    menuTravel = findDestination(world->string.text, episode->string.text);
}

void bindLanEvent(NLPage* page, int kind, const NLString64* name, NLEventHandler* handler)
{
    // Keep Coherent's native argument decoding and ownership. Only replace
    // the member entry point on the matching page, before it is registered.
    if (page->vtable == image + mainMenuVtable && mainMenuDocument) {
        if (strcmp(name->string.text, "OnJoinServer") == 0)
            handler->callback = (void (*)())&joinPressed;
        else if (strcmp(name->string.text, "OnCreateServer") == 0)
            handler->callback = (void (*)())&hostPressed;
    } else if (hosting && page->vtable == image + mainMenuVtable && strcmp(name->string.text, "OnLevelSelected") == 0) {
        handler->callback = (void (*)())&travelPressed;
    } else if (page->vtable == image + lobbyPageVtable) {
        if (strcmp(name->string.text, "uiOnSelectedLevelChanged") == 0)
            handler->callback = (void (*)())&mapPressed;
        else if (strcmp(name->string.text, "uiOnSelectedGameModeChanged") == 0)
            handler->callback = (void (*)())&modePressed;
        else if (strcmp(name->string.text, "uiOnStartGamePressed") == 0)
            handler->callback = (void (*)())&startLevelPressed;
    }

    bindEvent(page, kind, name, handler);
}

void enterMenu(NLMainMenuState* menu)
{
    menuTravel = nullptr;
    serverTravel = nullptr;
    pausedTravel = nullptr;

    mainMenuDocument = true;

    callStateMethod(menuEnter, menu);
}

void leaveMenu(NLMainMenuState* menu)
{
    mainMenuDocument = false;

    callStateMethod(menuLeave, menu);
}

const char* describeCreationResult(unsigned int result)
{
    const char* text = creationResult(result);

    if (_ReturnAddress() == image + menuFailureReturn) {
        logMessage(text);
        connectionFailed = true;
    }

    return text;
}

void updateMenu(NLMainMenuState* state, float deltaTime)
{
    callStateMethod(menuTick, state, deltaTime);

    if (connectionFailed && sessionRequested) {
        // A failed direct connection leaves its ClientGameSession allocated.
        // Use the same deferred teardown as Leave Lobby before offering retry.
        if (state->state.client->session) {
            state->state.client->disconnectRequested = true;
            return;
        }

        if (at<NLSessionManager*>(sessionManagerPtr)->sessionActive ||
            !state->page || !readyForBindings(&state->page->base.page))
            return;

        state->sessionPending = false;
        sessionRequested = false;
        connectionFailed = false;

        triggerEvent(&state->page->base.page, "CSRMConnectionFailed");
        logMessage("Connection failed; the LAN setup menu is ready to retry.");
    }

    if (!connectPressed)
        return;

    connectPressed = false;

    if (state->sessionPending)
        return;

    if (hosting && at<int>(defaultServerPort) != port) {
        logMessage("The game's default server port has changed; expected UDP 10000.");
        triggerEvent(&state->page->base.page, "CSRMConnectionFailed");
        return;
    }

    char message[128];

    if (hosting)
        sprintf_s(message, "Requesting LAN host at %s:%hu", address, port);
    else
        sprintf_s(message, "Requesting direct-IP join to %s:%hu", address, port);
    logMessage(message);

    sessionRequested = true;
    selected = &destinations[0];
    selectedMode = playerLayer::cooperative;
    selectionRequested = false;
    startPressed = autoStart;
    lastCount = lastSlot = -1;

    if (hosting) {
        callStateMethod(hostFromMenu, state);
    } else {
        NLNetworkAddress serverAddress;

        makeAddress(&serverAddress, address, port);
        ((Join)(image + joinFromMenu))(state, &serverAddress);
        destroyAddress(&serverAddress);
    }
}

NLLoadingParameters* makeLevelParameters(NLLoadingParameters* result, int mode, const NLString* world, const NLString* episode,
                          const NLString* jumpPoint, bool loadJumpPointLayer, int saveSlot)
{
    if (mode == 5 && saveSlot == -1) {
        const Destination* const destination = findDestination(worldName, episode->text);

        if (destination && strcmp(jumpPoint->text, jumpPointForMode(*destination)) == 0)
            loadJumpPointLayer = true;
    }

    if (mode == 3 && !jumpPoint->length) {
        const Destination* const map = findDestination(world->text, episode->text);

        if (map) {
            MakeLevelName makeName = (MakeLevelName)(image + makeLevelName);
            NLLevelName entry;

            makeName(&entry, jumpPointForMode(*map));
            makeLoadingParameters(result, mode, world, episode, &entry.string, true, saveSlot);
            destroyString(&entry.string);

            return result;
        }
    }

    return makeLoadingParameters(result, mode, world, episode, jumpPoint, loadJumpPointLayer, saveSlot);
}

void reportRoster(int count, int slot)
{
    if (count == lastCount && slot == lastSlot)
        return;

    lastCount = count;
    lastSlot = slot;

    char status[160];
    const char* role = "join";

    if (hosting)
        role = "host";

    if (count > 0)
        sprintf_s(status, "Control LAN %s | %s:%hu | lobby players: %d | local slot: %d", role, address, port, count, slot);
    else
        sprintf_s(status, "Control LAN %s | %s:%hu | waiting for lobby roster", role, address, port);

    logMessage(status);

    if (!lobbyWindow) {
        if (NLGameWindow* const window = gameWindow()) {
            lobbyWindow = windowHandle(window);

            if (lobbyWindow)
                DefWindowProcW(lobbyWindow, WM_GETTEXT, ARRAYSIZE(originalTitle), (LPARAM)originalTitle);
        }
    }

    // CSRM's input subclass uses both ANSI and Unicode window procedures.
    // Use the window's Unicode title storage directly, for both get and set.
    wchar_t title[ARRAYSIZE(status)];

    if (lobbyWindow && MultiByteToWideChar(CP_UTF8, 0, status, -1, title, ARRAYSIZE(title)))
        DefWindowProcW(lobbyWindow, WM_SETTEXT, 0, (LPARAM)title);
}

void enterLobby(NLLobbyState* lobby)
{
    bindHudDeathPin();
    bindPropRenderPin();
    // This state survives a disconnect. Only a roster and selection from
    // this session may enable Start, including on an automatic launch.
    NLVector emptyNames{};
    using AssignNames = NLVector* (*)(NLVector*, const NLVector*);

    ((AssignNames)(image + assignPlayerNames))(&lobby->playerNames, &emptyNames);
    clearString(&lobby->world.string);
    clearString(&lobby->episode.string);

    lobby->gameMode = 0;
    activeMode = playerLayer::cooperative;
    lobbyDocument = true;

    callStateMethod(lobbyEnter, lobby);
}

void updateLobby(NLLobbyState* lobby, float deltaTime)
{
    // The native lobby tick can construct the initial loading parameters
    // before leaving this state. Use the server-confirmed selection here.
    if (lobby->gameMode >= playerLayer::cooperative && lobby->gameMode <= playerLayer::survival)
        activeMode = (playerLayer::Mode)lobby->gameMode;

    callStateMethod(lobbyTick, lobby, deltaTime);

    if (!sessionRequested)
        return;

    const NLClientSession* const session = gameSession(lobby->state.client);

    if (!session)
        return;

    if (hosting && lobby->state.client->closing) {
        // The host cannot wait for the local server to expel its own slot.
        // Finish the Leave operation on the next client update, after the
        // normal handler has installed its return-to-menu callback.
        lobby->state.client->disconnectRequested = true;
        return;
    }

    // The server's roster includes the in-process host. Until the first
    // roster arrives, the guest's transport also reports slot zero.
    int count = (int)lobby->playerNames.count;
    int slot = -1;

    if (count > 0)
        slot = clientIndex(session);

    reportRoster(count, slot);

    if (count != 2)
        startPressed = autoStart;

    if (!hosting || slot != 0 || lobby->startPending)
        return;

    if (!selectionRequested) {
        selectionRequested = true;

        NLLevelName world, episode;
        MakeLevelName makeName = (MakeLevelName)(image + makeLevelName);

        makeName(&world, worldName);
        makeName(&episode, selected->episode);

        ((SelectLevel)(image + selectLobbyLevel))(lobby, &world, &episode);
        ((SelectMode)(image + selectLobbyMode))(lobby, selectedMode);

        destroyString(&episode.string);
        destroyString(&world.string);

        char status[96];
        sprintf_s(status, "Requested %s / %s, mode %u from the LAN lobby.", worldName, selected->episode, (unsigned)selectedMode);
        logMessage(status);
        return;
    }

    // These are updated by the server's selection callback. Both RPCs must
    // have taken effect before the original Start Game handler runs.
    if (startPressed && count == 2 && lobby->gameMode == selectedMode &&
        findDestination(lobby->world.string.text, lobby->episode.string.text) == selected) {
        // Flow connections cache their callbacks when the level is loaded.
        bindPlayerPins();
        activeMode = selectedMode;

        char status[96];
        sprintf_s(status, "Server confirmed %s / %s, mode %u; requesting level start.", worldName, selected->episode, (unsigned)selectedMode);
        logMessage(status);

        startPressed = false;
        callStateMethod(startLobbyLevel, lobby);
    }
}

void enterServerLoading(NLServerLoadingState* state)
{
    roundState = {};
    loadedPlayers = 0;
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
    memset(respawns, 0, sizeof(respawns));

    AcquireSRWLockExclusive(&frameLock);
    serverGameplay = {};
    ReleaseSRWLockExclusive(&frameLock);

    callStateMethod(serverLoadingEnter, state);
}

void clearEpisodeName(NLString* name)
{
    // The by-ID loader clears this name after resolving the destination.
    // Unlike Reload Episode, Start Loading Episode assumes the caller has
    // already released the old layers, including the placed player batch.
    if (_ReturnAddress() == image + 0x5EF6A8) {
        NLWorldLoader* loader = CONTAINING_RECORD(name, NLWorldLoader, episode);
        NLEpisodeManager* episodes = loader->loadedWorld->episodes;

        if (episodes->currentEpisode) {
            callStateMethod(0x2EC6C0, episodes, loader->loadJumpPointLayer);

            NLVector& listeners = loader->episodeUnloaded.callbacks;

            for (uint32_t i = 0; i < listeners.count; ++i) {
                const NLCallback callback = ((NLCallback*)listeners.data)[i];

                callback.invoke(callback.receiver);
            }

            // The transport survives level travel. Discard the departed
            // episode's dynamic property bindings before the new ones bind.
            constexpr unsigned dynamicState = 254;
            NLWorld* world = loader->loadedWorld;
            NLMultiplayerServer* server = (NLMultiplayerServer*)world->transport;
            NLWorldFacade* facade;

            if (world->role == 1) {
                NLMultiplayerClient* client = (NLMultiplayerClient*)world->transport;
                facade = &client->stateFacade;
            } else {
                facade = &server->stateFacade;
            }

            using Clear = void (*)(NLStreamingManager*, int);
            Clear clear = (Clear)(netImage + 0x2CB80);

            clear(facade->managers[dynamicState], world->role);

            if (world->role == 2) {
                for (NLPeerFrames& peer : server->peers)
                    peer.needsInitialFrame.bits[dynamicState / 64] |= peer.enabled.bits[dynamicState / 64] & (1ULL << (dynamicState % 64));
            }
        }
    }

    clearString(name);
}

void updateSectorUnload(NLWorldLoader* loader, const NLLoadingParameters& parameters)
{
    // Episode travel keeps the world alive. Its loader waits for the old
    // episode's object batches, but only ticks those batches in the next phase.
    if (parameters.mode == 5 && loader->progress == 3)
        callStateMethod(0x375F40, loader->loadedWorld->objectBatches);
}

void updateServerLoading(NLServerLoadingState* state, float deltaTime)
{
    updateSectorUnload(state->loader, state->parameters);
    callStateMethod(serverLoadingTick, state, deltaTime);
}

void enterLoading(NLLoadingState* state)
{
    displayedScore = {};
    lastModels = {};
    memset(spawnedProps, 0, sizeof(spawnedProps));
    memset(spawnedWeapons, 0, sizeof(spawnedWeapons));
    memset(spawnedEnemies, 0, sizeof(spawnedEnemies));
    memset(displayRoots, 0, sizeof(displayRoots));
    followedAvatar = 0;

    AcquireSRWLockExclusive(&frameLock);
    receivedGameplay = false;
    clientGameplay = {};
    ReleaseSRWLockExclusive(&frameLock);

    callStateMethod(loadingEnter, state);

    const NLLoadingParameters& parameters = state->parameters;
    const char* world = worldName;

    if (parameters.mode == 3)
        world = parameters.world.string.text;

    loadingLanWorld = (parameters.mode == 3 || parameters.mode == 5) && findDestination(world, parameters.episode.string.text);

    if (loadingLanWorld) {
        if (!hosting)
            at<Byte>(serverStreamingReady) = 0;

        char status[192];
        sprintf_s(status, "ClientStateLoadingLevel: %.40s / %.40s / %.40s | local slot: %d",
                  world, parameters.episode.string.text, parameters.jumpPoint.string.text, lastSlot);
        logMessage(status);
    }
}

void showRoundScore(NLHudPage* hud, const RoundScore& score)
{
    if (!score.mode || memcmp(&score, &displayedScore, sizeof(score)) == 0 ||
        !hud->inputEnabled || !readyForBindings(&hud->base.page))
        return;

    using View = NLView* (*)(NLUISystem*, uint32_t);
    NLView* view = at<View>(getViewSlot)(hud->base.page.system, hud->base.page.viewIndex);
    NLUIBinder* binder = view->methods->binder(view);

    if (!binder)
        return;

    char text[144];

    if (score.mode == playerLayer::deathmatch) {
        if (score.finished) {
            const char* winner = "Guest";

            if (score.kills[0] >= score.killLimit)
                winner = "Host";

            sprintf_s(text, "%s wins %u - %u | Next round loading", winner, score.kills[0], score.kills[1]);
        } else {
            sprintf_s(text, "Deathmatch | Host %u : Guest %u | First to %u", score.kills[0], score.kills[1], score.killLimit);
        }
    } else if (score.finished == 2) {
        strcpy_s(text, "Survival | Encounter cleared | Next round loading");
    } else {
        sprintf_s(text, "Survival | %u of 2 players alive", score.alive);

        if (score.finished)
            strcat_s(text, " | Next round loading");
    }

    binder->methods->beginEvent(binder, "CSRMScore", 1);
    binder->methods->stringValue(binder, text);
    binder->methods->endEvent(binder);

    displayedScore = score;
    logMessage(text);
}

void updateLoading(NLLoadingState* state, float deltaTime)
{
    updateSectorUnload(state->loader, state->parameters);

    if (!hosting && loadingLanWorld && !at<Byte>(serverStreamingReady)) {
        const NLClientSession* const session = gameSession(state->state.client);

        if (session && avatarSelectionFinished(session)) {
            // In retail the server sets this process-local flag on entering
            // episode streaming. Its later avatar-selection reply (including
            // "no avatar") is observable on a remote client. The loader still
            // checks its own layers, streaming jobs and textures afterward.
            at<Byte>(serverStreamingReady) = 1;
            logMessage("Host finished level setup; continuing guest episode streaming.");
        }
    }

    callStateMethod(loadingTick, state, deltaTime);
}

void followLocalAvatar(NLEntity* avatar)
{
    NLCharacterManager* characters = at<NLCharacterManager*>(clientCharacters);
    NLPlayerCameraRig* camera = at<NLPlayerCameraRig*>(playerCameraState);

    if (characters && camera && camera->tailCamera && camera->firstPersonCamera) {
        callStateMethod(registerCharacter, characters, avatar, 1);
        ((void (*)())(image + connectPlayerCamera))();
        followedAvatar = avatar->globalID;
    }
}

void updateHealthEffect(NLHudPage* hud, HealthEffect effect)
{
    if (effect == noHealthSample)
        return;

    // #global::gfx_low_health is shared by the campaign scripts. Drive the
    // renderer instance, never the server's graph state or health callbacks.
    NLEntity* owner = entityForID(clientOwner | 0x1AB0DC95B3A8809C);
    NLComponent* state = owner ? componentWithTable(owner, coreImage + 0x5A6A08) : nullptr;
    NLGfxGraphInstance* graph = state ? (NLGfxGraphInstance*)state->instance : nullptr;
    if (graph && graph->graphEnabled) {
        bool low = effect == lowHealth || effect == criticalHealth;
        if (low != *graph->graphEnabled) {
            if (low)
                callCoreMethod(0xE32E0, graph);
            else
                callCoreMethod(0xE3340, graph);
        }
        if (low)
            callCoreMethod(0xE2D00, graph, 0x53B4F9AAu, effect == criticalHealth ? 1.0f : 0.5f, 0.0f); // Intensity
    }

    bool dying = effect == dead;
    if (!hud->modelsBound || hud->deathVisible == dying)
        return;

    callStateMethod(showHudDeath, hud, dying);
    if (dying || hud->base.fadeMode == 2) {
        hud->base.fadeSeconds = 0.5f;
        hud->base.fadeDelay = dying ? 5.5f : 0.0f;
        hud->base.finishFade = !dying;
        hud->base.fadeMode = dying ? 2 : 1;
        hud->base.appearanceTimeout = dying ? 60.0f : 0.0f;
    }
}

void enterInGame(NLInGameState* state)
{
    callStateMethod(inGameEnter, state);

    if (loadingLanWorld) {
        NLClientSession* session = state->state.client->session;
        NLClientController* controller = nullptr;
        NLEntity* avatar = nullptr;

        if (session)
            controller = playerController(session);

        if (controller)
            avatar = avatarObject(controller);

        if (avatar) {
            followLocalAvatar(avatar);
        } else if (!hosting && controller && at<int>(activeCamera) == 1 && at<void*>(playerCamera)) {
            // Camera 0 already follows the replicated character. Only change
            // the view; leave the guest's controller and input ownership alone.
            at<int>(activeCamera) = 0;
            logMessage("Guest observing the host through the player camera.");
        }

        const char* avatarStatus = "none";
        uint64_t id = 0;

        if (avatar) {
            avatarStatus = "present";
            id = avatar->globalID;
        }

        char status[128];
        sprintf_s(status, "Entered ClientStateInGame | local slot: %d | local avatar: %s | ID: %016llx",
                  lastSlot, avatarStatus, id);

        logMessage(status);
        loadingLanWorld = false;
    }
}

void updateGuestHud(NLHudPage* hud)
{
    callStateMethod(hudUpdate, hud);

    if (!hud->modelsBound || !hud->inputEnabled || !readyForBindings(&hud->base.page))
        return;

    AcquireSRWLockShared(&frameLock);
    GuestHudState state = clientGameplay.guestHud;
    bool received = receivedGameplay;
    ReleaseSRWLockShared(&frameLock);

    if (!received || !state.health.maxHealth)
        return;

    using View = NLView* (*)(NLUISystem*, uint32_t);
    NLView* view = at<View>(getViewSlot)(hud->base.page.system, hud->base.page.viewIndex);

    // Health and targeting components are server-only. Publish their values to
    // the same bound Coherent models that UIHud::update uses in single-player.
    using Binding = void* (*)(NLView*, const void*);
    NLHUDAbilityResource& resource = hud->abilityModel->data;

    if (memcmp(&resource, &state.resource, sizeof(resource)) != 0) {
        resource = state.resource;
        view->methods->updateModel(view, &resource, ((Binding)(image + 0x592B50))(view, &resource));
    }

    if (memcmp(&hud->health, &state.health, sizeof(state.health)) != 0) {
        hud->health = state.health;
        view->methods->updateModel(view, &hud->health, ((Binding)(image + 0x592180))(view, &hud->health));
    }

    NLHudWeaponModel* model = hud->weaponModel;

    if (memcmp(&model->weaponData, &state.weapon, sizeof(state.weapon)) != 0) {
        model->weaponData = state.weapon;
        view->methods->updateModel(view, &model->weaponData, ((Binding)(image + 0x5A9E10))(view, &model->weaponData));
    }

    model->reticle = state.reticle;
    callStateMethod(0x592D90, hud->reticleModel, view, model);

    if (model->aiming != state.aiming) {
        if (NLUIBinder* binder = view->methods->binder(view)) {
            binder->methods->beginEvent(binder, "onPlayerAimChanged", 1);
            binder->methods->boolValue(binder, state.aiming);
            binder->methods->endEvent(binder);
            model->aiming = state.aiming;
        }
    }
}

void advanceMotion(PlayerMotion& motion, const NLCharacterInputFrame& input, float dt)
{
    const float* q = input.cameraRotation;
    float forwardX = 2 * (q[1]*q[3] + q[0]*q[2]);
    float forwardZ = 1 - 2 * (q[1]*q[1] + q[2]*q[2]);
    float length = fmaxf(sqrtf(forwardX*forwardX + forwardZ*forwardZ), 0.001f);

    float side = input.movement[0], forward = input.movement[1];
    float speed = 4.5f;

    if (input.aim > 0)
        speed = 2.3f;
    else if (input.sprint)
        speed = 6.5f;

    speed /= length * fmaxf(1, sqrtf(side*side + forward*forward));
    float targetX = (side*forwardZ + forward*forwardX)*speed;
    float targetZ = (forward*forwardZ - side*forwardX)*speed;

    float dx = targetX - motion.velocity[0], dz = targetZ - motion.velocity[2];
    float blend = fminf(1, 18*dt / fmaxf(sqrtf(dx*dx + dz*dz), 0.001f));

    motion.velocity[0] += dx * blend;
    motion.velocity[2] += dz * blend;

    if (motion.supported) {
        if (input.jump)
            motion.velocity[1] = 6.5f;
        else
            motion.velocity[1] = 0;

        motion.supported = !input.jump;
    } else {
        motion.velocity[1] -= 18 * dt;
    }

    for (int i = 0; i < 3; ++i)
        motion.position[i] += motion.velocity[i] * dt;
}

bool hasMotionCapsule(const PlayerMotion& player)
{
    return player.alive && validPosition(player.position) && player.radius > 0 && player.radius < 2 &&
           player.height >= 2*player.radius && player.height < 4 && player.contactOffset > 0 && player.contactOffset < 1;
}

bool hitsOtherPlayer(const GameplayFrame& frame, const float* direction, float distance)
{
    int other = 1 - lastSlot;

    if (!hasMotionCapsule(frame.players[other]))
        return false;

    // Neither client creates physics controllers for the replicated Jesses.
    // Sweep their server capsules directly, with PhysX's X axis turned upright.
    NLPxCapsule shapes[playerLimit];
    NLPxPose poses[playerLimit];

    for (int i = 0; i < playerLimit; ++i) {
        const PlayerMotion& player = frame.players[i];

        shapes[i] = {2, player.radius, player.height*0.5f - player.radius};
        poses[i] = {{0, 0, 0.70710678f, 0.70710678f},
                    {player.position[0], player.position[1] + player.contactOffset + player.height*0.5f, player.position[2]}};
    }

    NLPxSweepHit hit{};
    // PxHitFlags is a 16-bit class passed indirectly by this DLL's x64 ABI.
    const uint16_t flags = 0;

    return sweepGeometry(direction, distance, &shapes[lastSlot], &poses[lastSlot], &shapes[other], &poses[other], &hit, &flags, 0);
}

void predictLocalMotion(NLTransform& pose, NLTransformComponent* root, NLGameClientController* controller,
                        const GameplayFrame& frame, float tick, float deltaTime)
{
    const PlayerMotion& base = frame.players[lastSlot];

    if (!validPosition(base.velocity) || (base.layer != 10 && base.layer != 12) || !(tick > 0 && tick <= 0.1f))
        return;

    PlayerMotion motion = base;

    // History contains the frames actually sent, including accumulated jump
    // edges. Rebase on the server's last consumed input, then replay at most
    // 150 ms. Between sends include the input just read in this window.
    float remaining = 0.15f;
    uint32_t lastInput = base.inputFrame;
    uint64_t count = controller->historyEnd;

    if (count > 10)
        count = 10;

    for (uint64_t i = controller->historyEnd - count; i < controller->historyEnd && remaining > 0; ++i) {
        const NLCharacterInputFrame& input = controller->history[i % 10];

        if ((int32_t)(input.frameIndex - lastInput) > 0) {
            float step = fminf(remaining, tick);

            advanceMotion(motion, input, step);
            remaining -= step;
            lastInput = input.frameIndex;
        }
    }

    if (remaining > 0 && (int32_t)(controller->input.frameIndex - lastInput) > 0)
        advanceMotion(motion, controller->input, fminf(remaining, fminf(tick, deltaTime)));

    if (!validPosition(motion.position))
        return;

    float direction[] = {motion.position[0] - base.position[0], motion.position[1] - base.position[1], motion.position[2] - base.position[2]};
    float distance = sqrtf(direction[0]*direction[0] + direction[1]*direction[1] + direction[2]*direction[2]);

    if (distance > 0.00001f) {
        for (float& axis : direction)
            axis /= distance;

        for (const WallContact& wall : base.walls) {
            float towards = -(direction[0]*wall.normalX + direction[2]*wall.normalZ) / 127.0f;

            if (towards > 0.001f)
                distance = fminf(distance, wall.clearanceMM*0.001f / towards);
        }

        // PhysX measures the controller foot below the capsule by its contact
        // offset, and sweeps that far beyond the requested displacement.
        float from[] = {base.position[0], base.position[1] + base.contactOffset, base.position[2]};
        float to[3];

        for (int i = 0; i < 3; ++i)
            to[i] = from[i] + direction[i]*(distance + base.contactOffset);

        void* scene = at<GetScene>(0xCDC428)(&root->component);
        NLPhysicsQueryHit hit{};

        if (distance > 0 && scene && !castCapsule(scene, base.radius, base.height, from, to, base.layer, at<Group>(0xCDC430)(root->component.owner), &hit) &&
            !hitsOtherPlayer(frame, direction, distance + base.contactOffset)) {
            for (int i = 0; i < 3; ++i)
                pose.position[i] += direction[i]*distance;
        }
    }
}

void loadPlayerLayerFrame(NLStreamingManager* manager, uint32_t from, float fraction, uint32_t to,
                          const NLLoadFilter* filter, int role)
{
    uint32_t ids[playerLimit];
    NLVector excluded{ids, 0, playerLimit};

    if (role == 1 && filter->mode == 0 && manager->initialFrame != UINT32_MAX) {
        for (uint32_t id : displayRoots) {
            if (id && (id >> 24) == manager->index)
                ids[excluded.count++] = id;
        }
    }

    if (!excluded.count) {
        loadStreamingFrame(manager, from, fraction, to, filter, role);
        return;
    }

    // Do not let the delayed world interpolation rewind a root between its
    // render updates. The rest of the player layer still loads the same frame.
    NLLoadFilter remaining{1, &excluded, filter->propagate};

    loadStreamingFrame(manager, from, fraction, to, &remaining, role);
    manager->loadedClientFrame = from;
}

void updateAvatarMotion(int slot, NLEntity* avatar, NLGameClientController* controller, const GameplayFrame& frame,
                        float tick, float deltaTime)
{
    const PlayerMotion& sample = frame.players[slot];
    NLTransformComponent* root = nullptr;

    if (avatar)
        root = entityTransform(avatar);

    if (!root || !hasMotionCapsule(sample) || !validRotation(sample.rotation) ||
        root->parentHandle || root->teleportSequence != sample.teleport) {
        displayRoots[slot] = 0;
        return;
    }

    NLTransform pose = root->world;
    memcpy(pose.position, sample.position, sizeof(sample.position));
    memcpy(pose.rotation, sample.rotation, sizeof(sample.rotation));

    if (controller)
        predictLocalMotion(pose, root, controller, frame, tick, deltaTime);

    if (displayRoots[slot] == root->component.networkID) {
        const NLTransform& last = root->world;
        float blend = -expm1f(-25.0f * fmaxf(0, deltaTime));
        float dot = 0, norm = 0;

        for (int i = 0; i < 3; ++i)
            pose.position[i] = last.position[i] + blend*(pose.position[i] - last.position[i]);

        for (int i = 0; i < 4; ++i)
            dot += last.rotation[i]*pose.rotation[i];

        for (int i = 0; i < 4; ++i) {
            float target = pose.rotation[i];

            if (dot < 0)
                target = -target;

            pose.rotation[i] = last.rotation[i] + blend*(target - last.rotation[i]);
            norm += pose.rotation[i]*pose.rotation[i];
        }

        float scale = 1.0f / sqrtf(norm);

        for (float& axis : pose.rotation)
            axis *= scale;
    }

    displayRoots[slot] = root->component.networkID;

    // Camera, skeleton and item attachments all read these two world pins.
    // This is a render-time pose, so neither pin should contain a fixed tick.
    setPreviousWorldTransform(root, &pose);
    setWorldTransform(root, &pose);
}

void handleInGameAction(NLInGameState* inGame, const uint32_t* action)
{
    callStateMethod(inGameAction, inGame, action);
    // Loadout can open synchronously inside the native tick. Cancel its
    // single-player pause request before that same tick consumes it.
    if (inGame->gameplayMenuOpen && inGame->pauseRequested && inGame->state.client->session->parameters.kind > 1)
        inGame->pauseRequested = false;
}

void updateLanInGame(NLInGameState* inGame, float deltaTime)
{
    if (pausedTravel) {
        const Destination* map = pausedTravel;
        pausedTravel = nullptr;

        loadSector(clientLoadEpisode, inGame->state.client->session, map);
        return;
    }

    if (menuTravel) {
        serverTravel = menuTravel;
        menuTravel = nullptr;
    }

    callStateMethod(inGameTick, inGame, deltaTime);

    GameplayFrame frame;

    AcquireSRWLockShared(&frameLock);
    bool received = receivedGameplay && GetTickCount64() - receivedAt < 500;
    frame = clientGameplay;
    ReleaseSRWLockShared(&frameLock);

    if (received && lastSlot >= 0 && lastSlot < playerLimit) {
        updateHealthEffect(inGame->hud, frame.healthEffect[lastSlot]);
        showRoundScore(inGame->hud, frame.score);
        applyPropPoses(frame);
        applyFracture(frame);
        applyEnemies(frame);
        applyEquippedWeapons(frame);

        NLClientSession* session = inGame->state.client->session;
        NLGameClientController* controller = nullptr;
        NLEntity* avatar = nullptr;

        if (session)
            controller = (NLGameClientController*)session->controller;

        if (controller)
            avatar = avatarObject(&controller->base);

        if (!avatar)
            followedAvatar = 0;
        else if (avatar->globalID != followedAvatar)
            followLocalAvatar(avatar);

        float tick = inGame->worldUpdateLogic->tickInterval;
        updateAvatarMotion(lastSlot, avatar, controller, frame, tick, deltaTime);

        NLEntity* other = avatarForSlot(clientOwner, 1 - lastSlot);
        updateAvatarMotion(1 - lastSlot, other, nullptr, frame, tick, deltaTime);
    } else {
        memset(displayRoots, 0, sizeof(displayRoots));
    }
}

void handlePauseAction(NLPauseState* pause, const uint32_t* action)
{
    if (!pausedTravel && *action == *at<const uint32_t*>(0xCDBAA8)) {
        using CurrentLoad = const NLEpisodeAction* (*)(NLStateMachine*);
        const NLEpisodeAction* load = ((CurrentLoad)(image + 0x1A4730))(pause->state.machine);

        if (load && load->saveSlot == -1)
            pausedTravel = findDestination(worldName, load->episode.string.text);

        if (pausedTravel) {
            callStateMethod(0x4E1F10, pause);
            return;
        }
    }

    NLWorldUpdateLogic* logic = pause->state.client->worldUpdateLogic;

    if (*action == at<uint32_t>(preUpdateAction) && logic && (void*)logic->methods == image + multiplayerWorldUpdateVtable) {
        // The game sends its scaled elapsed time before collecting player
        // input. Use the same queued parameters the in-game state consumes.
        const NLParameterQueue& queue = pause->state.machine->actions;

        if (queue.count && queue.capacity) {
            size_t index = ((size_t)queue.first + queue.count - 1) % queue.capacity;
            const NLPreUpdateParameters* parameters = (const NLPreUpdateParameters*)queue.entries[index];

            if (parameters)
                logic->methods->prepare(logic, parameters->elapsed);
        }
    }

    ((PauseAction)(image + connectionLostAction))(pause, action);
}

void updateMultiplayerPause(NLPauseState* pause, float deltaTime)
{
    memset(displayRoots, 0, sizeof(displayRoots));

    NLWorldUpdateLogic* logic = pause->state.client->worldUpdateLogic;

    // Both clients still receive frames while one is in the local menu.
    // Leaving the last in-game step count frozen can starve UI rendering.
    if (logic && (void*)logic->methods == image + multiplayerWorldUpdateVtable) {
        NLMultiplayerClient* transport = logic->transport;

        if (transport && transport->receivedCount >= transport->minimumFrames)
            logic->methods->update(logic, deltaTime);
    }

    callStateMethod(pauseTick, pause, deltaTime);
}

void leaveLobby(NLLobbyState* lobby)
{
    if (lobby->gameMode == playerLayer::deathmatch || lobby->gameMode == playerLayer::survival)
        activeMode = (playerLayer::Mode)lobby->gameMode;
    else
        activeMode = playerLayer::cooperative;

    lobbyDocument = false;

    if (sessionRequested) {
        if (lobbyWindow)
            DefWindowProcW(lobbyWindow, WM_SETTEXT, 0, (LPARAM)originalTitle);

        lobbyWindow = nullptr;
        sessionRequested = false;
        logMessage("Left the LAN lobby.");
    }

    callStateMethod(lobbyLeave, lobby);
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

bool useLocalPresentationCharacter()
{
    // These are RIP-relative loads in the retail HUD and inventory bindings.
    // Redirect just their source, not the process-wide server manager. The
    // client manager already tracks the locally assigned Jesse.
    constexpr size_t reads[] = {
        0x1F973F, // CameraSetManager chooses the retail aim/ability camera from this player
        0x3A9E6F, // stock page fade waits for the character's outfit and weapon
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

    size_t size = reads[_countof(reads) - 1] + 7 - reads[2];
    WritableRegion camera(reads[0], 7, image, PAGE_EXECUTE_READWRITE);
    WritableRegion fade(reads[1], 7, image, PAGE_EXECUTE_READWRITE);
    WritableRegion models(reads[2], size, image, PAGE_EXECUTE_READWRITE);

    if (!camera.writable || !fade.writable || !models.writable)
        return false;

    for (size_t rva : reads) {
        int32_t displacement = (int32_t)(clientCharacters - (rva + 7));
        memcpy(image + rva + 3, &displacement, 4);
    }

    for (size_t rva : systems)
        image[rva + 1] = 1; // local mission flow systems

    FlushInstructionCache(GetCurrentProcess(), image + reads[0], 7);
    FlushInstructionCache(GetCurrentProcess(), image + reads[1], 7);
    FlushInstructionCache(GetCurrentProcess(), image + reads[2], size);

    return true;
}

bool install()
{
    // Both roles read Control's real preferences. Only campaign save slots
    // need separate names: LAN autosaves must not replace a solo checkpoint.
    constexpr char stockSlot[] = "savegame-slot-%02d";
    constexpr char hostSlot[sizeof(stockSlot)] = "csrm-host-%02d";
    constexpr char joinSlot[sizeof(stockSlot)] = "csrm-join-%02d";
    constexpr char missingPage[] = "uiresources\\northlight\\multiplayerLobby.ui";
    constexpr char packagedPage[sizeof(missingPage)] = "uiresources\\p7\\index.ui";

    if (at<OpenArchive>(openArchiveSlot) != openArchive || at<decltype(selectAvatars)>(selectAvatarsSlot) != selectAvatars ||
        at<Teleport>(teleportSlot) != teleport || at<decltype(setAvatarPrediction)>(entityPredictionSlot) != setAvatarPrediction ||
        at<AIFrame>(aiEndFrameSlot) != updateEndOfFrame || at<decltype(waitForAIJobs)>(aiWaitSlot) != waitForAIJobs ||
        at<WorldBaseline>(worldBaselineSlot) != createWorldBaseline ||
        at<decltype(sendManagerReady)>(managerReadySlot) != sendManagerReady ||
        at<ClientAction>(clientActionSlot) != sendClientAction ||
        !pointsToEntry(developerModeSlot, developerMode) || !pointsToEntry(outfitInitSlot, outfitInit) ||
        memcmp(image + saveSlotFormat, stockSlot, sizeof(stockSlot)) != 0 ||
        memcmp(image + lobbyPagePath, missingPage, sizeof(missingPage)) != 0 ||
        at<Mutex>(instanceMutexSlot) != originalMutex || at<decltype(processWindowEvents)>(processEventsSlot) != processWindowEvents ||
        at<EnableManager>(enableManagerSlot) != enableManager || at<decltype(ownsPhysicsScene)>(0xCDD1F8) != ownsPhysicsScene ||
        at<BreakEvents>(0xCDBC88) != syncBreakEvents || *(decltype(rpcCallerIndex)*)(coreImage + 0x58C6A0) != rpcCallerIndex ||
        at<ServerAction>(serverActionSlot) != sendServerAction ||
        at<LoadingParameters>(loadingParametersSlot) != makeLoadingParameters || at<decltype(clearString)>(0xCDE420) != clearString ||
        !pointsToEntry(soundUpdateSlot, soundUpdate) || !pointsToEntry(serverReadInputSlot, serverReadInput) ||
        !pointsToEntry(hudUpdateSlot, hudUpdate) || !pointsToEntry(hudBindSlot, hudBind) || !pointsToEntry(setupTimelineSlot, setupTimeline) ||
        at<BuildDelta>(buildDeltaSlot) != buildDelta || at<ApplyDelta>(applyDeltaSlot) != applyDelta ||
        *(LoadStreamingFrame*)(netImage + loadStreamingFrameSlot) != loadStreamingFrame ||
        at<decltype(loadPage)>(loadPageSlot) != loadPage || at<BindEvent>(bindEventSlot) != bindEvent ||
        at<decltype(creationResult)>(creationResultSlot) != creationResult ||
        *(ReadResource*)(uiImage + readResourceSlot) != readResource ||
        !pointsToEntry(serverLoadingEnterSlot, serverLoadingEnter) || !pointsToEntry(serverLoadingTickSlot, serverLoadingTick) ||
        !pointsToEntry(loadingEnterSlot, loadingEnter) || !pointsToEntry(loadingTickSlot, loadingTick) ||
        !pointsToEntry(inGameEnterSlot, inGameEnter) || !pointsToEntry(inGameTickSlot, inGameTick) || !pointsToEntry(inGameActionSlot, inGameAction) ||
        !pointsToEntry(pauseTickSlot, pauseTick) || !pointsToEntry(pauseActionSlot, connectionLostAction) ||
        !pointsToEntry(menuEnterSlot, menuEnter) || !pointsToEntry(menuTickSlot, menuTick) || !pointsToEntry(menuLeaveSlot, menuLeave) ||
        !pointsToEntry(lobbyEnterSlot, lobbyEnter) || !pointsToEntry(lobbyTickSlot, lobbyTick) || !pointsToEntry(lobbyLeaveSlot, lobbyLeave))
        return false;

    // XInput loads plugins on the startup thread before these states exist.
    // Obtain every writable region before changing the first one. The menu
    // and lobby vtables share one read-only page in this version.
    WritableRegion states(inGameTickSlot, menuLeaveSlot - inGameTickSlot + sizeof(&leaveMenu));
    WritableRegion serverLoad(serverLoadingTickSlot, serverLoadingEnterSlot - serverLoadingTickSlot + sizeof(&enterServerLoading));
    WritableRegion pause(pauseTickSlot, pauseActionSlot - pauseTickSlot + sizeof(PauseAction));

    WritableRegion mutex(instanceMutexSlot, sizeof(Mutex));
    WritableRegion events(processEventsSlot, sizeof(processWindowEvents));
    WritableRegion subscriptions(enableManagerSlot, sizeof(EnableManager));
    WritableRegion breaks(0xCDBC88, sizeof(BreakEvents));
    WritableRegion caller(0x58C6A0, sizeof(rpcCallerIndex), coreImage);
    WritableRegion ai(aiEndFrameSlot, sizeof(AIFrame));
    WritableRegion staticScene(0xCDD1F8, sizeof(ownsPhysicsScene));
    WritableRegion baseline(worldBaselineSlot, sizeof(WorldBaseline));
    WritableRegion focus(clientActionSlot, sizeof(ClientAction));
    WritableRegion backgroundWindow(developerModeSlot, sizeof(GameCondition));

    WritableRegion outfit(outfitInitSlot, sizeof(&initializeGuestOutfit));
    WritableRegion actions(serverActionSlot, sizeof(ServerAction));
    WritableRegion loading(loadingParametersSlot, sizeof(LoadingParameters));
    WritableRegion episodeName(0xCDE420, sizeof(clearString));
    WritableRegion sound(soundUpdateSlot, sizeof(&updateGuestSound));

    WritableRegion pageLoader(loadPageSlot, sizeof(loadPage));
    WritableRegion pageBindings(bindEventSlot, sizeof(BindEvent));
    WritableRegion creation(creationResultSlot, sizeof(creationResult));
    WritableRegion resources(readResourceSlot, sizeof(ReadResource), uiImage);

    WritableRegion slots(saveSlotFormat, sizeof(stockSlot));
    WritableRegion page(lobbyPagePath, sizeof(missingPage));

    WritableRegion archives(openArchiveSlot, sizeof(OpenArchive));
    WritableRegion avatars(selectAvatarsSlot, sizeof(selectAvatars));
    WritableRegion prediction(entityPredictionSlot, sizeof(setAvatarPrediction));
    WritableRegion placement(teleportSlot, sizeof(Teleport));
    WritableRegion input(serverReadInputSlot, sizeof(&readServerInput));
    WritableRegion timeline(setupTimelineSlot, sizeof(&setupLanTimeline));
    WritableRegion hudMethods(hudUpdateSlot, sizeof(&updateGuestHud));

    WritableRegion layerFrames(loadStreamingFrameSlot, sizeof(loadStreamingFrame), netImage);
    WritableRegion createDelta(buildDeltaSlot, sizeof(BuildDelta));
    WritableRegion readDelta(applyDeltaSlot, sizeof(ApplyDelta));

    if (!states.writable || !serverLoad.writable || !pause.writable || !mutex.writable || !subscriptions.writable || !actions.writable || !loading.writable ||
        !episodeName.writable || !staticScene.writable || !sound.writable || !pageLoader.writable || !pageBindings.writable || !resources.writable || !creation.writable ||
        !slots.writable || !page.writable || !events.writable || !breaks.writable || !caller.writable ||
        !ai.writable || !baseline.writable || !focus.writable || !backgroundWindow.writable || !outfit.writable ||
        !archives.writable || !avatars.writable || !prediction.writable || !placement.writable ||
        !input.writable || !timeline.writable || !hudMethods.writable || !layerFrames.writable || !createDelta.writable || !readDelta.writable)
        return false;

    if (!hosting && !useLocalPresentationCharacter())
        return false;

    if (hosting)
        memcpy(image + saveSlotFormat, hostSlot, sizeof(stockSlot));
    else
        memcpy(image + saveSlotFormat, joinSlot, sizeof(stockSlot));

    memcpy(image + lobbyPagePath, packagedPage, sizeof(missingPage));

    at<Mutex>(instanceMutexSlot) = &createProfileMutex;
    at<decltype(processWindowEvents)>(processEventsSlot) = &processCappedWindowEvents;

    if (hosting) {
        *(decltype(rpcCallerIndex)*)(coreImage + 0x58C6A0) = &identifyLoadingPlayer;
        at<BreakEvents>(0xCDBC88) = &rememberBreak;
        at<decltype(&updateServerLoading)>(serverLoadingTickSlot) = &updateServerLoading;
        at<decltype(&enterServerLoading)>(serverLoadingEnterSlot) = &enterServerLoading;
        at<decltype(&setupLanTimeline)>(setupTimelineSlot) = &setupLanTimeline;
        at<decltype(&readServerInput)>(serverReadInputSlot) = &readServerInput;
        at<BuildDelta>(buildDeltaSlot) = &buildGameplayDelta;
        at<decltype(selectAvatars)>(selectAvatarsSlot) = &selectPlayerAvatars;
        at<GameCondition>(developerModeSlot) = &allowBackgroundWindow;
        at<AIFrame>(aiEndFrameSlot) = &finishServerAIFrame;
        at<EnableManager>(enableManagerSlot) = &enableLevelManager;
    }

    if (!hosting) {
        at<decltype(ownsPhysicsScene)>(0xCDD1F8) = &ownsGuestScene;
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

    at<decltype(loadPage)>(loadPageSlot) = &loadLanPage;
    at<BindEvent>(bindEventSlot) = &bindLanEvent;
    at<decltype(creationResult)>(creationResultSlot) = &describeCreationResult;
    *(ReadResource*)(uiImage + readResourceSlot) = &readMenuResource;

    at<OpenArchive>(openArchiveSlot) = &openPlayerLayer;
    at<decltype(setAvatarPrediction)>(entityPredictionSlot) = &setLanEntityPrediction;
    at<Teleport>(teleportSlot) = &placeAtJumpPoint;
    at<ClientAction>(clientActionSlot) = &dispatchClientAction;

    at<LoadingParameters>(loadingParametersSlot) = &makeLevelParameters;
    at<decltype(clearString)>(0xCDE420) = &clearEpisodeName;

    at<PauseAction>(pauseActionSlot) = &handlePauseAction;
    at<decltype(&updateMultiplayerPause)>(pauseTickSlot) = &updateMultiplayerPause;

    at<decltype(&updateLoading)>(loadingTickSlot) = &updateLoading;
    at<decltype(&enterLoading)>(loadingEnterSlot) = &enterLoading;
    at<decltype(&enterInGame)>(inGameEnterSlot) = &enterInGame;

    at<decltype(&updateLobby)>(lobbyTickSlot) = &updateLobby;
    at<decltype(&enterLobby)>(lobbyEnterSlot) = &enterLobby;
    at<decltype(&leaveLobby)>(lobbyLeaveSlot) = &leaveLobby;

    at<decltype(&updateMenu)>(menuTickSlot) = &updateMenu;
    at<decltype(&enterMenu)>(menuEnterSlot) = &enterMenu;
    at<decltype(&leaveMenu)>(menuLeaveSlot) = &leaveMenu;

    return true;
}

double launchFrameCap(const wchar_t* overrideValue)
{
    wchar_t value[32] = L"60";

    if (!overrideValue) {
        wchar_t path[MAX_PATH];
        DWORD length = GetModuleFileNameW(nullptr, path, _countof(path));

        if (length && length < _countof(path)) {
            // Read the INI beside the executable, independent of the working directory.
            wchar_t* name = wcsrchr(path, L'\\') + 1;
            wcscpy_s(name, _countof(path) - (name - path), L"dxgi.ini");
            GetPrivateProfileStringW(L"Render.FrameRate", L"TargetFPS", L"60", value, _countof(value), path);
        }

        overrideValue = value;
    }

    wchar_t* end;
    double fps = wcstod(overrideValue, &end);

    if (!*end && fps >= 1 && fps <= 1000)
        return fps;

    return 60;
}

bool readLaunchArguments(int count, wchar_t** args, double& fps)
{
    constexpr wchar_t addressOption[] = L"-csrm-address=", capOption[] = L"-csrm-frame-cap=";
    const wchar_t* ip = nullptr;
    const wchar_t* cap = nullptr;
    bool joining = false;

    for (int i = 1; i < count; ++i) {
        const wchar_t* arg = args[i];

        if (!_wcsicmp(arg, L"-csrm-host"))
            hosting = true;
        else if (!_wcsicmp(arg, L"-csrm-join"))
            joining = true;
        else if (!_wcsicmp(arg, L"-csrm-start-level"))
            autoStart = true;
        else if (!_wcsnicmp(arg, addressOption, _countof(addressOption) - 1))
            ip = arg + _countof(addressOption) - 1;
        else if (!_wcsnicmp(arg, capOption, _countof(capOption) - 1))
            cap = arg + _countof(capOption) - 1;
    }

    if (!hosting && !joining)
        return false;

    if ((hosting && joining) || (joining && autoStart)) {
        logMessage("Specify one LAN role. Only the host can start the level.");
        return false;
    }

    if (hosting && !ip)
        ip = L"127.0.0.1";

    if (ip && (!WideCharToMultiByte(CP_UTF8, 0, ip, -1, address, sizeof(address), nullptr, nullptr) || !validAddress(address))) {
        logMessage("Invalid unicast IPv4 address.");
        return false;
    }

    fps = launchFrameCap(cap);

    return true;
}

void initialize(HMODULE plugin)
{
    HMODULE exe = GetModuleHandleW(nullptr);

    if (exe != GetModuleHandleW(L"Control_DX11.exe"))
        return;

    int count;
    wchar_t** args = CommandLineToArgvW(GetCommandLineW(), &count);
    double fps = 60;
    bool lan = args && readLaunchArguments(count, args, fps);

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

    ownsPhysicsScene = exported<decltype(ownsPhysicsScene)>(physics, "?isOwnerOfScene@physics@@YA_NW4NetworkRole@net@@@Z");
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
    physicsLayer = exported<decltype(physicsLayer)>(physics, "?getPhysicsLayer@CharacterController@physics@@QEBAHXZ");
    castCapsule = exported<decltype(castCapsule)>(physics, "?castCapsuleRay@physics@@YA_NPEAVPhysicsScene@1@MMAEBV?$Vector3Template@M@m@@1HHAEAURayCastResult@1@@Z");
    sweepGeometry = exported<decltype(sweepGeometry)>(GetModuleHandleW(L"physx3common_x64.dll"), "?sweep@PxGeometryQuery@physx@@SA_NAEBVPxVec3@2@MAEBVPxGeometry@2@AEBVPxTransform@2@12AEAUPxSweepHit@2@V?$PxFlags@W4Enum@PxHitFlag@physx@@G@2@M@Z");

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

    readResource = (ReadResource)(uiImage + readResourceRva);
    bindEvent = exported<BindEvent>(ui, "?bind@Page@ui@@AEAAXW4BindType@Binding@2@AEBV?$InplaceString@$0EA@@r@@PEAVIEventHandler@UIGT@Coherent@@@Z");
    creationResult = exported<decltype(creationResult)>(core, "?getCreationResultString@GameSession@coregame@@SAPEBDW4GameSessionCreationResult@2@@Z");
    triggerEvent = exported<decltype(triggerEvent)>(ui, "?triggerEvent@Page@ui@@IEAAXPEBD@Z");
    readyForBindings = exported<decltype(readyForBindings)>(ui, "?isReadyForBindings@Page@ui@@IEBA_NXZ");

    originalMutex = exported<Mutex>(rl, "??0NamedMutex@r@@QEAA@AEBV?$InplaceString@$0IA@@1@_N@Z");
    namedMutex = exported<NamedMutex>(rl, "??0NamedMutex@r@@QEAA@PEBD_N@Z");
    makeAddress = exported<MakeAddress>(net, "??0NetworkAddress@net@@QEAA@PEBDG@Z");

    updateEndOfFrame = exported<AIFrame>(bonsai, "?updateEndOfFrame@BonsaiManager@bonsai@@QEAAXM@Z");
    waitForAIJobs = exported<decltype(waitForAIJobs)>(bonsai, "?waitForAIJobs@BonsaiManager@bonsai@@QEAAXXZ");

    createWorldBaseline = exported<WorldBaseline>(net, "?createWorldStateBaseline@NetworkStateFacade@net@@QEAAXW4NetworkRole@2@@Z");
    sendManagerReady = exported<decltype(sendManagerReady)>(net, "?sendManagerReady@NetworkGameClient@net@@QEAAXE@Z");

    destroyAddress = exported<decltype(destroyAddress)>(net, "??1NetworkAddress@net@@QEAA@XZ");
    destroyString = exported<decltype(destroyString)>(rl, "??1String@r@@IEAA@XZ");
    clearString = exported<decltype(clearString)>(rl, "?clear@String@r@@QEAAXXZ");

    makeLoadingParameters = exported<LoadingParameters>(core, "??0ProgramFlowLoadingStateParameters@coregame@@QEAA@V?$OSPEnum@W4Mode@ProgramFlowLoadingStateParameters@coregame@@@r@@AEBVString@3@11_NH@Z");
    avatarSelectionFinished = exported<decltype(avatarSelectionFinished)>(core, "?isAvatarSelectionFinished@ClientGameSession@coregame@@QEBA_NXZ");
    playerController = exported<decltype(playerController)>(core, "?getPlayerController@ClientGameSession@coregame@@QEAAPEAVClientPlayerController@2@XZ");
    avatarObject = exported<decltype(avatarObject)>(core, "?getAvatarObject@ClientPlayerController@coregame@@QEAAPEAVEntityState@2@XZ");
    setAvatarPrediction = exported<decltype(setAvatarPrediction)>(rl, "?setClientSidePrediction@GameObjectState@r@@UEAAX_N@Z");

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
    loadPage = exported<decltype(loadPage)>(ui, "?loadPage@Page@ui@@QEAAXXZ");
    sendServerAction = exported<ServerAction>(core, "?sendAction@GameServerBase@coregame@@QEAAXAEBUID@StateMachineDefinition@r@@PEAUEventParameters@45@@Z");
    serverRunning = exported<decltype(serverRunning)>(core, "?isRunning@GameServerBase@coregame@@QEBA_NXZ");
    gameSession = exported<decltype(gameSession)>(core, "?getGameSession@GameClientBase@coregame@@QEBAPEBVClientGameSession@2@XZ");
    clientIndex = exported<decltype(clientIndex)>(core, "?getClientIndex@ClientGameSession@coregame@@QEBAHXZ");

    gameWindow = exported<decltype(gameWindow)>(core, "?getInstance@GameWindow@coregame@@SAPEAV12@XZ");
    windowHandle = exported<decltype(windowHandle)>(core, "?getHWND@GameWindow@coregame@@QEBAPEAUHWND__@@XZ");
    processWindowEvents = exported<decltype(processWindowEvents)>(core, "?processEvents@GameWindow@coregame@@QEAAXXZ");
    sendClientAction = exported<ClientAction>(core, "?sendActionThreadSafe@GameClientBase@coregame@@QEAAXAEBUID@StateMachineDefinition@r@@@Z");

    QueryPerformanceFrequency(&counterFrequency);
    frameTicks = (LONGLONG)ceil(counterFrequency.QuadPart / fps);
    frameTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_MODIFY_STATE | SYNCHRONIZE);

    if (!ownsPhysicsScene || !serverLoadEpisode || !clientLoadEpisode || !buildDelta || !applyDelta || !updateRenderOutputPins || !bodyCount || !getPivot || !setPivot || !physicsLayer || !castCapsule || !sweepGeometry ||
        !rpcCallerIndex || !streamedResourceType || !readyResource || !instantiated || !syncBreakEvents || !getPackageRoot ||
        !setWorldTransform || !setPreviousWorldTransform || !clientSpawner || !spawnProp || !despawnProp || !setItemHolder || !equipItem ||
        !originalMutex || !namedMutex || !makeAddress || !destroyAddress || !destroyString || !clearString ||
        !makeLoadingParameters || !avatarSelectionFinished || !enableManager || !sendServerAction ||
        !serverRunning || !gameSession || !clientIndex || !playerController || !avatarObject || !setAvatarPrediction ||
        !gameWindow || !windowHandle || !processWindowEvents || !updateEndOfFrame || !waitForAIJobs || !createWorldBaseline ||
        !sendManagerReady || !loadPage || !sendClientAction || !openArchive || !allocateGameMemory || !makeMemoryFile ||
        !globalIDMap || !findObject || !serverController || !serverPlayerCount || !bindAvatar || !selectAvatars ||
        !teleport || !bindEvent || !creationResult || !triggerEvent || !readyForBindings || !prepareMenu(plugin) || !install()) {
        logMessage("LAN setup did not match this build. No changes applied.");
        return;
    }

    char message[64];
    sprintf_s(message, "LAN launch armed. Frame cap: %.2f FPS.", fps);
    logMessage(message);
}
}

BOOL WINAPI DllMain(HINSTANCE plugin, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
        initialize(plugin);
    else if (reason == DLL_PROCESS_DETACH && frameTimer)
        CloseHandle(frameTimer);

    return TRUE;
}
