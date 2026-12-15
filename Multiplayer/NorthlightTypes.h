#pragma once

#include <stddef.h>
#include <stdint.h>

// Partial layouts for DX11 0.0.269.9979. Gaps are deliberately unnamed in
// the analysis: only fields used or identified in the retail code are listed.
struct NLString {
    char* inlineBuffer;
    char* text;
    uint32_t inlineCapacity;
    uint32_t capacity;
    uint32_t length;
    unsigned char reserved[4];
};

struct NLLevelName {
    NLString string;
    char storage[128];
};

struct NLString64 {
    NLString string;
    char storage[64];
};

struct NLPath {
    NLString string;
    char storage[256];
};

struct NLNetworkAddress {
    NLLevelName host;
    uint16_t port;
};

struct NLNamedMutex {
    NLLevelName name;
    void* handle;
};

struct NLVector {
    void* data;
    uint32_t count;
    uint32_t capacity;
    uint8_t flags;
    unsigned char reserved[7];
};

struct NLCallback {
    void* receiver;
    void (*invoke)(void* receiver);
};

struct NLBoolCallback {
    void* receiver;
    void (*invoke)(void* receiver, bool succeeded);
};

struct NLIntervalCallback {
    void* receiver;
    void (*invoke)(void* receiver, float seconds);
};

struct NLResultCallback {
    void* receiver;
    void (*invoke)(void* receiver, unsigned int resultCode);
};

struct NLClientSession;

struct NLSessionCreatedCallback {
    void* receiver;
    void (*invoke)(void* receiver, unsigned int resultCode, NLClientSession* session);
};

struct NLDelegate {
    NLVector callbacks;
    unsigned char reserved[24];
};

struct NLMenuParameters {
    void* vtable;
    int reason;
};

struct NLUISystem;

struct NLPage {
    void* vtable;
    void* resourceListenerVtable;
    NLUISystem* system;
    uint32_t viewIndex;
    unsigned char reserved[4];
    uint64_t resourceID;
    bool interactive;
    bool updating;
    bool closing;
    bool visible;
    bool visibilityChanged;
    unsigned char reserved2[3];
    int renderPriority;
    unsigned char reserved3[4];
    NLVector bindings;
    unsigned char reserved4[8];
    NLVector resourceRequests;
    bool resourceLock;
    unsigned char reserved5[7];
    NLVector pendingGroups;
    bool groupsUnsorted;
    unsigned char reserved6[7];
    NLVector resourceGroups;
};

struct NLGameUIPage {
    NLPage page;
    bool bindingsReady;
    unsigned char reserved;
    bool refreshInputModels;
    unsigned char reserved2;
    float fadeSeconds, fadeDelay;
    bool finishFade;
    unsigned char reserved3[3];
    uint32_t fadeMode;
    float appearanceTimeout;
    void* subtitleModel;
    void* localeModel;
};

struct NLHudWeaponModel;

struct NLHUDAbilityResource {
    float current;
    int maximum;
    bool deficit;
    unsigned char reserved[3];
};

struct NLHudAbilityModel {
    void* view;
    unsigned char activeAbilities[8];
    NLHUDAbilityResource data;
    unsigned char reserved[4];
    void* character;
    struct NLAbilityResourceState* resource;
    void* abilities[4];
};

struct NLHUDHealth {
    float health, minimumRegen, maxRegen;
    int maxHealth, state;
    bool healing;
    unsigned char reserved[3];
    float visibilityTimer;
};

struct NLHUDCrosshair {
    int targetType;
    float reticuleSize, minReticuleSize, scatterProfileSize;
    bool inCover;
    unsigned char reserved[3];
    float kickback;
    int crosshairType;
};

struct NLHudReticleModel {
    unsigned char reserved[24];
    NLHUDCrosshair crosshair;
    unsigned char reserved2[4];
    float fov;
};

struct NLHudMode {
    int playerMode;
    bool visible, demo;
};

struct NLHudPage {
    NLGameUIPage base;
    NLDelegate menuClosed;
    uint32_t characterHandle, clientHandle;
    unsigned char reserved3[4];
    bool modelsBound;
    bool deathVisible;
    bool inputEnabled;
    unsigned char reserved4[33];
    NLHudWeaponModel* weaponModel;
    unsigned char reserved5[24];
    NLHudAbilityModel* abilityModel;
    NLHudReticleModel* reticleModel;
    unsigned char reserved6[160];
    bool conversationActive;
    unsigned char reserved7[23];
    NLHUDHealth health;
    NLHudMode mode;
};

struct NLOptionIntegration {
    void* vtable;
    bool mainMenuMode;
    unsigned char reserved[7];
};

struct NLUIOptionsModel {
    void* vtable;
    unsigned char reserved[264];
};

struct NLMainMenuPage {
    NLGameUIPage base;
    NLDelegate levelSelected;
    NLDelegate startMission;
    NLDelegate continueGame;
    NLDelegate resume;
    NLDelegate restartCheckpoint;
    NLDelegate restartLevel;
    NLDelegate quitToMenu;
    NLDelegate createServer;
    NLDelegate joinServer;
    NLDelegate exit;
    int menuMode;
    unsigned char reserved3[4];
    NLString64 defaultWorld;
    NLVector levels;
    bool connectionLostNotification;
    bool showAttract;
    unsigned char reserved4[6];
    NLOptionIntegration graphics;
    NLOptionIntegration controls;
    unsigned char reserved5[8];
    NLOptionIntegration audio;
    NLOptionIntegration gameplay;
    NLOptionIntegration interfaceOptions;
    NLUIOptionsModel graphicsModel;
    unsigned char reserved6[8];
    NLUIOptionsModel controlsModel;
    NLUIOptionsModel audioModel;
    NLUIOptionsModel gameplayModel;
    NLUIOptionsModel interfaceModel;
    unsigned char reserved7[8];
    NLString64 profileName;
};

struct NLLobbyPage {
    NLPage page;
    NLDelegate start;
    NLDelegate changeLevel;
    NLDelegate changeMode;
    NLDelegate exit;
    NLDelegate ready;
    int menuMode;
};

struct NLEventHandler {
    void* vtable;
    NLPage* page;
    void (*callback)();
    int thisAdjustment;
};

struct NLGameClient;

struct NLParameterQueue {
    void** entries;
    uint32_t first;
    unsigned char reserved[4];
    uint32_t count;
    uint32_t capacity;
    unsigned char reserved2[8];
};

struct NLStateMachine {
    unsigned char reserved[64];
    void* currentState;
    unsigned char reserved2[80];
    NLParameterQueue actions;
    NLParameterQueue transitions;
    unsigned char reserved3[32];
    NLVector states;
    uint32_t activeStateID;
};

struct NLClientState {
    void* vtable;
    NLStateMachine* machine;
    NLGameClient* client;
};

struct NLMultiplayerClient;
struct NLWorldUpdateLogic;

struct NLWorldStepStatus {
    bool active;
    bool skipRender;
};

struct NLWorldUpdateMethods {
    void* destructor;
    void (*update)(NLWorldUpdateLogic* logic, float deltaTime);
    const NLWorldStepStatus* (*getStepStatus)(const NLWorldUpdateLogic* logic);
    void (*prepare)(NLWorldUpdateLogic* logic, double elapsed);
};

struct NLPreUpdateParameters {
    void* vtable;
    double elapsed;
};

struct NLWorldUpdateLogic {
    NLWorldUpdateMethods* methods;
    void* world;
    NLMultiplayerClient* transport;
    double updateSeconds;
    uint32_t previousStepCount;
    uint32_t previousNetworkStep;
    float tickInterval;
    unsigned char reserved3[4];
    NLWorldStepStatus stepStatus;
    unsigned char reserved4[6];
    double accumulatedTime;
    uint32_t maxSteps;
    uint32_t stepCount;
};

struct NLInGameState {
    NLClientState state;
    unsigned char reserved[688];
    NLWorldUpdateLogic* worldUpdateLogic;
    unsigned char reserved2[16];
    NLHudPage* hud;
    bool gameplayMenuOpen;
    bool pauseRequested;
    bool pausePending;
    bool menuTransitionActive;
};

struct NLPauseState {
    NLClientState state;
    unsigned char reserved[8];
    NLMainMenuPage* page;
};

struct NLMainMenuState {
    NLClientState state;
    unsigned char reserved[704 - sizeof(NLClientState)];
    NLMenuParameters parameters;
    NLMainMenuPage* page;
    bool sessionPending;
};

struct NLLobbyState {
    NLClientState state;
    bool pageReady;
    bool startPending;
    unsigned char reserved[6];
    NLLobbyPage* page;
    NLNetworkAddress serverAddress;
    NLVector playerNames;
    NLLevelName world;
    NLLevelName episode;
    uint8_t gameMode;
};

struct NLLoadingParameters {
    void* vtable;
    int mode;
    unsigned char reserved[4];
    NLLevelName world;
    NLLevelName episode;
    NLLevelName jumpPoint;
    bool loadJumpPointLayer;
    unsigned char reserved2[3];
    int saveSlot;
};

struct NLEpisodeManager {
    unsigned char reserved[312];
    NLVector episodes;
    void* currentEpisode;
};

struct NLLayerManager {
    unsigned char reserved[32];
    struct NLWorld* world;
    NLVector layers;
};

struct NLLayerRecord {
    unsigned char reserved[144];
    int role;
    unsigned char padding[4];
    void* layer;
    unsigned char reserved2[8];
    uint64_t layerID;
    unsigned char reserved3[24];
    bool global;
    unsigned char reserved4[7];
    uint64_t pathHash;
};

struct NLWorld {
    unsigned char reserved[840];
    int role;
    unsigned char reserved2[4];
    void* transport;
    unsigned char reserved3[8];
    NLEpisodeManager* episodes;
    NLLayerManager* layers;
    unsigned char reserved4[64];
    void* objectBatches;
};

struct NLWorldLoader {
    unsigned char reserved[144];
    NLDelegate episodeUnloaded;
    unsigned char beforePaths[448];
    NLPath worldDirectory, world, episode, jumpPoint;
    bool loadJumpPointLayer;
    unsigned char reserved2;
    bool noJumpPoint;
    unsigned char reserved3[21];
    NLCallback completion;
    unsigned char reserved4[152];
    NLWorld* loadedWorld;
    unsigned char reserved5[20];
    int progress;
};

struct NLLoadingState {
    NLClientState state;
    NLWorldLoader* loader;
    NLLoadingParameters parameters;
    NLPage* page;
    bool finished;
    bool serverNotified;
};

struct NLSessionAction {
    void* vtable;
    NLString64 world, episode, jumpPoint;
    bool loadJumpPointLayer;
    unsigned char reserved[3];
    int saveSlot;
};

struct NLEpisodeAction {
    void* vtable;
    NLString64 episode, jumpPoint;
    int saveSlot;
};

struct NLSessionParameters {
    int kind;
    unsigned char reserved[4];
    NLString64 world;
    NLString64 episode;
    NLString64 jumpPoint;
    bool loadJumpPointLayer;
    unsigned char reserved2[3];
    int saveSlot;
    bool autoJoin;
    bool host;
    unsigned char reserved3[6];
    NLNetworkAddress address;
    NLString64 sessionName;
    int gameMode;
    float tickInterval;
};

struct NLLocalServerRunner {
    unsigned char reserved[8];
    bool gameModeOne;
    unsigned char reserved2[15];
    bool startRequested;
    unsigned char reserved3[7];
    NLSessionParameters parameters;
    NLBoolCallback started;
    unsigned char reserved4[8];
    NLBoolCallback stopped;
};

struct NLClientController {
    void* vtable;
    NLDelegate avatarAssigned;
    NLDelegate avatarCleared;
    unsigned char reserved[16];
    NLClientSession* session;
    uint64_t avatarID;
};

struct NLCharacterInputFrame {
    void* vtable;
    uint32_t networkID;
    unsigned char reserved[4];
    uint32_t inputIndex, frameIndex;
    float movement[2];
    bool jump, jumpHeld;
    unsigned char reserved2[2];
    float shoot;
    bool reload, melee, slam;
    unsigned char reserved3;
    float aim;
    bool switchWeapon, sprint, dodge;
    unsigned char reserved4;
    float cameraInput[2];
    bool ability1, ability2, secondaryLaunch, dropLaunch, use, confirm, cancel, compel, crouch;
    unsigned char reserved5[3];
    float cameraRotation[4]; // w, x, y, z on the wire
    float cameraPosition[3];
    bool inventoryLeft, inventoryUp, inventoryRight, inventoryDown;
};

struct NLGameClientController {
    NLClientController base;
    uint32_t inputIndex;
    unsigned char reserved[836];
    NLCharacterInputFrame input;
    uint64_t historyEnd, historyStart;
    NLCharacterInputFrame history[10];
    NLCharacterInputFrame* publishedInput;
};

struct NLStream;

struct NLServerSessionRPC {
    void* vtable;
    unsigned char reserved[8];
    void* sendLock;
    uint32_t lockOwner;
    uint32_t lockDepth;
    NLStream* output;
    unsigned char reserved2[8];
    uint16_t interfaceID;
};

struct NLClientSession {
    unsigned char reserved[248];
    NLSessionParameters parameters;
    NLDelegate rosterChanged;
    NLDelegate selectionChanged;
    NLDelegate tickIntervalChanged;
    unsigned char reserved2[8];
    NLNetworkAddress serverAddress;
    NLGameClient* client;
    unsigned char reserved4[96];
    NLServerSessionRPC serverRPC;
    unsigned char reservedRPC[592];
    NLClientController* controller;
    unsigned char reserved5[32];
    bool leavePending;
    unsigned char reserved6[3];
    float leaveTimeout;
    NLCallback leaveComplete;
    bool connected;
    bool avatarSelectionFinished;
};

struct NLGameClient {
    void* vtable;
    NLDelegate sessionConnected;
    NLDelegate transportDisconnected;
    NLDelegate sessionDestroyed;
    NLStateMachine stateMachine;
    NLClientSession* session;
    unsigned char reserved2[168];
    void* transport;
    unsigned char reserved3[8];
    NLUISystem* ui;
    unsigned char reservedUI[104];
    void* worldLoader;
    NLWorldUpdateLogic* worldUpdateLogic;
    unsigned char reserved4[16];
    NLClientController* inputController;
    unsigned char reservedInput[136];
    bool gameplayActive;
    unsigned char reservedGameplay[7];
    NLResultCallback sessionCreated;
    NLCallback sessionClosing;
    bool closing;
    bool disconnectRequested;
};

struct NLServerSession {
    unsigned char reserved[248];
    NLSessionParameters parameters;
    unsigned char reserved2[48];
    NLLevelName world;
    NLLevelName episode;
    unsigned char reserved3[568];
    NLVector players;
};

struct NLServerController {
    unsigned char reserved[136];
    NLServerSession* session;
    int clientIndex;
    unsigned char reserved2[4];
    uint64_t avatarID;
};

struct NLGameServerController {
    NLServerController base;
    unsigned char reserved[8];
    bool waitingForInput;
    unsigned char alignInput[3];
    int inputBufferTarget;
    unsigned char reserved2[16];
    unsigned queuedInputs;
    unsigned char reserved3[828];
    NLCharacterInputFrame input;
    NLCharacterInputFrame* publishedInput;
};

struct NLServerPlayer {
    int slot;
    unsigned char reserved[4];
    NLServerController* controller;
    void* clientRPC;
    NLString64 name;
};

struct NLMultiplayerServer;

struct NLGameServer {
    unsigned char reserved[290];
    bool running;
    unsigned char reserved2[5];
    NLServerSession* session;
    NLMultiplayerServer* transport;
};

struct NLSessionManager {
    unsigned char reserved[48];
    NLGameClient* client;
    NLGameServer* server;
    NLLocalServerRunner* localServerRunner;
    unsigned char reserved2[112];
    bool sessionActive;
    unsigned char reserved3[7];
    NLClientSession* ownedSession;
    NLSessionCreatedCallback created;
    NLCallback destroyed;
};

struct NLServerState {
    void* vtable;
    NLStateMachine* machine;
    NLGameServer* server;
};

struct NLServerLoadingState {
    NLServerState state;
    NLLoadingParameters parameters;
    NLWorldLoader* loader;
    bool hostFinished;
    bool serverFinished;
};

struct NLStartupOptions {
    unsigned char reserved[0x120];
    bool forceWindowed;
    unsigned char reserved2[0x0F];
    bool developerMode;
    unsigned char reserved3[0x0A];
    bool skipToMenu;
    unsigned char reserved4[0xBA];
    bool resizable;
    unsigned char reserved5[0x210];
    bool alwaysInFocus;
    unsigned char reserved6[0x8c8 - 0x408];
    float tickRate;
};

struct NLEntity {
    void* vtable;
    unsigned char reserved[8];
    uint8_t networkUpdateState;
    unsigned char padding[7];
    uint64_t globalID;
    unsigned char reserved2[8];
    uint32_t instanceHandle;
    uint32_t flags;
    uint32_t hideReasons;
    unsigned char reservedVisibility[52];
    NLVector components;
    unsigned char reserved4[8];
    uint64_t archetypeID;
};

struct NLComponent {
    void* vtable;
    uint32_t networkID;
    unsigned char reserved[4];
    uint8_t networkUpdateState;
    unsigned char padding[7];
    uint64_t globalID;
    void* instance;
    NLEntity* owner;
};

struct NLTimelineState;

struct NLTimelineComponent {
    void* vtable;
    NLTimelineState* state;
    unsigned char reserved[32];
    void* resource;
};

struct __declspec(align(16)) NLTransform {
    float rotation[4];
    float position[4];
};

struct NLTransformComponent {
    NLComponent component;
    unsigned char reserved[144];
    NLTransform world;
    unsigned char reserved2[48];
    NLTransform previousWorld;
    unsigned char reserved3[72];
    uint32_t parentHandle;
    unsigned char reserved4[4];
    uint8_t teleportSequence;
};

struct NLTargetSelector {
    NLComponent component;
    unsigned char reserved[16];
    NLTransform camera;
    unsigned char reserved2[16];
    float aimPosition[4];
    unsigned char reserved3[80];
    float aimDirection[4];
    unsigned char reserved4[24];
    uint64_t targetID;
    unsigned char reserved5[33];
    bool hasTarget;
};

struct NLWeaponInputState {
    NLComponent component;
    unsigned char reserved[564];
    bool aiming;
};

struct NLHUDWeaponData {
    int currentEnergy, energyCapacity, ammoCapacity;
    float reloadTime, boostAmount, maxBoostAmount;
    int liveProjectileCount;
    bool hasAmmo;
    unsigned char reserved[3];
    float switchToTime, timeBetweenShots;
};

struct NLReticleInputs {
    int type;
    float maxSpread, spread, minimumSpread, kickback, cameraSpeed;
    int targetType;
};

struct NLGameInventory;

struct NLHudWeaponModel {
    NLGameInventory* inventory;
    NLComponent* activeWeapon;
    NLComponent* playerCamera;
    NLTargetSelector* targetSelector;
    NLComponent* weaponComponents[5];
    NLWeaponInputState* weaponInput;
    NLHUDWeaponData weaponData;
    unsigned char reserved[4];
    bool aiming;
    unsigned char reserved2[3];
    NLReticleInputs reticle;
};

struct NLGameInventory {
    NLComponent component;
    unsigned char reserved[88];
    bool scriptHolstered, skipHolsterTimer;
    unsigned char reserved2[422];
    int playerMode;
    unsigned char reserved3[12];
    const bool* launchActive;
    uint64_t launchPin;
    const bool* meleeActive;
    uint64_t meleePin;
    bool boosting;
    unsigned char reserved4[15];
    const bool* slamActive;
    uint64_t slamPin;
    const bool* shieldNeedsHolster;
    uint64_t shieldHolsterPin;
    bool shieldActive;
    unsigned char reserved5[15];
    const bool* compelActive;
    uint64_t compelPin;
    const bool* dead;
    uint64_t deadPin;
    uint64_t equippedID, equippedPin;
    bool weaponHolstered;
};

struct NLItemState {
    NLComponent component;
    unsigned char reserved[16];
    uint32_t holderOutput;
    unsigned char reserved2[8];
    bool equippedOutput;
    unsigned char reserved3[23];
    bool equipped;
    unsigned char reserved4[3];
    uint32_t holder;
};

struct NLGameWeaponState {
    NLComponent component;
    unsigned char reserved[777];
    bool dropped, requestedDrop, dropPending;
};

struct NLCharacterInputState {
    NLComponent component;
    unsigned char reserved[16];
    NLCharacterInputFrame* publishedInput;
    unsigned char reserved2[140];
    bool aiming;
    unsigned char reserved3[267];
    NLTransform camera;
};

struct NLHealthModel {
    NLCallback changed, dirty, died;
    NLBoolCallback full, low, critical;
    bool dead;
    unsigned char reserved;
    bool criticalHealth, lowHealth;
    float normalizedHealth;
    unsigned char reserved2[28];
    float minimumRegenFraction;
    int maxHealth;
    bool invulnerable, immortal;
};

struct NLGameHealth {
    NLComponent component;
    unsigned char reserved[16];
    float normalizedHealth;
    unsigned char reserved2[20];
    NLHealthModel* model;
    unsigned char reserved3[80];
    bool dead;
    unsigned char reserved4[11];
    int maxHealth;
    unsigned char reserved5[8];
    float maxRegenFraction;
    unsigned char reserved6[32];
    float health;
};

struct NLAbilityReceiver {
    NLComponent component;
    unsigned char reserved[272];
    bool beingHealed;
};

struct NLAbilityResourceState {
    NLComponent component;
    unsigned char reserved[16];
    float normalized;
    unsigned char reserved2[292];
    float maximum;
    unsigned char reserved3[22];
    bool deficit;
};

struct NLPlayerStatus {
    NLComponent component;
    unsigned char reserved[716];
    int publishedMode;
    unsigned char reserved2[28];
    int currentMode, overrideMode, returnMode, scriptMode;
};

struct NLRespawnEntry {
    NLEntity* deadAvatar;
    float respawnRemaining, despawnRemaining;
    NLServerController* controller;
    bool respawned, despawned;
    unsigned char reserved[6];
};

struct NLDeathManagerState {
    NLComponent component;
    unsigned char reserved[16];
    NLVector queue;
    NLServerSession* session;
    float respawnDelay, despawnDelay;
    bool restartCheckpoint;
    unsigned char reserved2[3];
    uint32_t spawnIndex;
    unsigned char reserved3[32];
    NLVector spawnTransforms;
};

struct NLDeathManager {
    void* vtable;
    NLDeathManagerState* state;
};

struct NLDeathPin {
    const char* name;
    unsigned char reserved[104];
    void (*onDeath)(NLDeathManagerState*, NLEntity*);
};

struct NLDamageReport {
    uint64_t victim, source;
    unsigned char reserved[80];
    float applied;
    unsigned char reserved2[24];
    bool dead;
};

struct NLDamageReceiver {
    void* vtable;
    NLComponent* state;
    unsigned char reserved[32];
    NLDamageReport lastReport;
};

struct NLWeaponRayPin {
    const char* name;
    unsigned char reserved[104];
    void (*fire)(NLComponent*, uint32_t, const float*, float, float);
};

struct NLScoreEntry {
    int slot;
    bool connected;
    char name[65];
    uint16_t kills, deaths, ping;
};

struct NLLeaderboardState {
    NLComponent component;
    unsigned char reserved[32];
    NLScoreEntry* scoresOutput;
    unsigned char reserved2[20];
    NLScoreEntry entries[64];
};

struct NLModeContent {
    unsigned char reserved[40];
    float despawnDelay, respawnDelay;
    int killsToWin;
};

struct NLModeState {
    NLComponent component;
    unsigned char reserved[8];
    NLModeContent* content;
    unsigned char reserved2[32];
    NLVector players;
};

struct NLDeathmatchRules {
    void* vtable;
    NLModeState* state;
    unsigned char reserved[208];
    bool finished;
    unsigned char padding[3];
    float restartDelay;
    uint32_t spawnIndex;
    unsigned char reserved2[28];
    const NLVector* spawnTransforms;
    unsigned char reserved3[8];
    const NLScoreEntry* scores;
};

struct NLSurvivalRules {
    void* vtable;
    NLModeState* state;
    unsigned char reserved[16];
    float restartDelay;
    int joined, alive;
    bool started;
    unsigned char reserved2[27];
    const NLVector* spawnTransforms;
    unsigned char reserved3[8];
    bool showLeaderboard;
};

struct NLEncounterCharacterRef {
    uint64_t id;
    unsigned char reserved[24];
};

struct NLPreplacedContent {
    unsigned char reserved[56];
    NLVector characterRefs;
};

struct NLPreplacedEncounter {
    NLComponent component;
    unsigned char reserved[8];
    NLPreplacedContent* content;
    unsigned char reserved2[96];
    NLVector characters, inactiveCharacters;
    bool respawnOnComplete, completeWhenEmpty, active, completed;
    int unresolved;
};

struct NLEncounterSpawner {
    NLComponent component;
    unsigned char reserved[304];
    int active;
    unsigned char reserved2[28];
    int encounterIndex;
    unsigned char reserved3[13];
    bool activationBlocked;
};

struct NLControllerShape {
    unsigned char reserved[128];
    NLTransform transform;
    float height, radius, maxStepHeight;
    bool player;
    unsigned char reserved2;
    bool usesGravity, inWorld;
};

struct NLPxExtendedVec3 {
    double x, y, z;
};

struct NLPxController;

struct NLPxControllerMethods {
    void* reserved[4];
    const NLPxExtendedVec3* (*getPosition)(const NLPxController*);
    bool (*setFootPosition)(NLPxController*, const NLPxExtendedVec3*);
    NLPxExtendedVec3* (*getFootPosition)(const NLPxController*, NLPxExtendedVec3* result);
    void* (*getActor)(const NLPxController*);
    void (*setStepOffset)(NLPxController*, float);
    void* reserved2[3];
    float (*getContactOffset)(const NLPxController*);
    void* reserved3[8];
    void (*setUserData)(NLPxController*, void*);
};

struct NLPxController {
    const NLPxControllerMethods* methods;
};

struct NLPxCapsule {
    int type;
    float radius, halfHeight;
};

struct NLPxPose {
    float rotation[4], position[3];
};

struct NLVec3 {
    float x, y, z;
};

struct __declspec(align(8)) NLPhysicsQueryHit {
    bool hit;
    unsigned char reserved[3];
    uint32_t entityHandle, bodyHandle;
    unsigned char reserved2[20];
    float fraction;
    NLVec3 position, contactPosition, contactNormal;
};

struct NLPxSweepHit {
    void* actor;
    void* shape;
    uint32_t faceIndex, reserved;
    uint16_t flags, padding;
    float position[3], normal[3], distance;
    uint32_t padTo16Bytes;
};

struct NLPhysicsController {
    NLControllerShape* shape;
    void* owner;
    NLTransform previousTransform;
    int group;
    unsigned char reserved[12];
    float velocity[4], groundVelocity[4];
    NLPxController *capsule, *secondaryCapsule;
    void *hitReport, *behaviorCallback;
    uint32_t shapesHit;
    unsigned char reserved2[28];
};

struct NLCharacterController {
    unsigned char reserved[32];
    NLPhysicsController* physics;
};

struct NLCharacterControllerState {
    NLComponent component;
    unsigned char reserved[64];
    NLTransform requestedMovement;
    unsigned char reserved2[28];
    bool supported;
};

struct NLLaunchObject {
    unsigned char reserved[344];
    uint32_t playerHandle, carrierHandle, reserved2, reserved3, rigidBodyHandle;
    unsigned char reserved4[100];
    uint32_t propHandle;
    unsigned char reserved5[20];
    bool character;
};

struct NLLaunchAbility {
    NLComponent component;
    unsigned char reserved[296];
    NLVector launchObjects;
    const NLLaunchObject* primaryObject;
};

struct NLShieldObject {
    uint32_t rigidBodyHandle, propHandle;
    unsigned char reserved[72];
};

struct NLShieldRock {
    uint32_t propHandle;
    unsigned char reserved[44];
};

struct NLShieldAbility {
    NLComponent component;
    unsigned char reserved[472];
    NLVector heldObjects;
    unsigned char reserved2[472];
    NLVector rockPool;
};

struct NLGfxGraphInstance {
    void* vtable;
    NLComponent* state;
    unsigned char reserved[32];
    const bool* graphEnabled;
};

struct NLCharacterMeshState {
    NLComponent component;
    unsigned char reserved[16];
    const NLTransform* currentWorld;
    unsigned char reservedCurrent[8];
    const NLTransform* previousWorld;
    unsigned char reservedMesh[264];
    uint64_t material;
    bool clientMesh;
    unsigned char reserved2[3];
    uint32_t invisibleReasons;
    uint64_t resourceID;
};

struct NLCharacterMeshInstance {
    unsigned char reserved[88];
    void* resource;
    unsigned char reserved2[72];
    void* renderObject;
};

struct NLHudDeathPin {
    const char* name;
    unsigned char reserved[104];
    void (*showDeath)(NLComponent*);
};

struct NLCollisionPackage {
    void* state;
    unsigned char reserved[16];
    NLVector bodyChunkOffsets;
    NLVector chunks;
    unsigned char beforeInScene[2];
    bool inScene;
    unsigned char beforeOwner[5];
    struct Owner {
        void* vtable;
        NLEntity* state;
    }* owner;
    void* resource;
    unsigned char reserved2[176];
    NLVector bodies;
};

struct NLPropBodyBones {
    const uint16_t* indices;
    uint16_t count;
    unsigned char reserved[14];
};

struct NLPropMeshMapping {
    unsigned char reserved[32];
    NLPropBodyBones subMeshes[2];
};

struct NLPropCollisionState {
    NLComponent component;
    unsigned char reserved[16];
    NLPropMeshMapping** mapping;
};

struct NLDynamicCollision {
    void* vtable;
    NLComponent* state;
    unsigned char reserved[16];
    const NLTransform* currentWorld;
    unsigned char reserved2[8];
    const NLTransform* previousWorld;
    unsigned char reserved3[100];
    bool visible;
    unsigned char reservedFlags[11];
    uint32_t subMesh;
    unsigned char reservedSubMesh[8];
    uint32_t setFlagsPin;
    unsigned char reservedPins[24];
    NLTransform renderWorld;
    unsigned char reserved4[16];
    NLVector currentBones;
    unsigned char reservedBones[8];
    NLVector previousBones;
    unsigned char reservedPrevious[8];
    NLVector visibleBones;
    size_t visibilityCount;
    unsigned char reservedMask[8];
    uint32_t setBonesPin;
    unsigned char reservedPackage[148];
    NLCollisionPackage* package;
    unsigned char reservedScene;
    bool wantsInScene;
};

struct NLRigidBody {
    unsigned char reserved[160];
    NLCollisionPackage* package;
    int bodyIndex;
};

struct NLArchetype {
    unsigned char reserved[560];
    NLVector components;
};

struct NLUIBinder;
struct NLView;

struct NLUIBinderMethods {
    void* reserved[5];
    void (*stringValue)(NLUIBinder*, const char*);
    void* reservedString[2];
    void (*byteValue)(NLUIBinder*, uint8_t);
    void* reserved2[7];
    void (*boolValue)(NLUIBinder*, bool);
    void* reserved3[13];
    void (*beginEvent)(NLUIBinder*, const char*, unsigned int);
    void (*endEvent)(NLUIBinder*);
};

struct NLUIBinder {
    NLUIBinderMethods* methods;
};

struct NLViewMethods {
    void* reserved[68];
    NLUIBinder* (*binder)(NLView*);
    void (*updateModel)(NLView*, const void* data, void* binding);
};

struct NLView {
    NLViewMethods* methods;
};

struct NLGlobalIDEntry {
    uint64_t globalID;
    void* object;
};

struct NLGlobalIDMap {
    unsigned char reserved[64];
    size_t endIndex;
    unsigned char reserved2[16];
    NLGlobalIDEntry* entries;
    unsigned char reserved3[0x4060 - 0x60];
    uint32_t readers;
    uint32_t writers;
    uint64_t writerThread;
};

struct NLOutfitEntry {
    int id;
    int status;
};

struct NLOutfitDefinition {
    NLOutfitEntry entry;
    unsigned char reserved[368];
};

struct NLOutfitContent {
    unsigned char reserved[16];
    NLVector outfits;
};

struct NLOutfitState {
    NLComponent component;
    unsigned char reserved[8];
    NLOutfitContent* content;
    int selectedID;
    int appliedID;
    int serverID;
    unsigned char reserved2[4];
    NLVector outfits;
};

struct NLCharacterManager {
    unsigned char reserved[20];
    uint32_t primaryHandle;
    unsigned char reserved2[24];
    NLComponent* playerProperties;
    NLGameInventory* inventory;
    NLComponent* trials;
    NLGameHealth* health;
    NLWeaponInputState* weaponInput;
    NLComponent* playerStatus;
    NLVector roster;
};

struct NLPlayerCameraRig {
    unsigned char reserved[1168];
    void* tailCamera;
    void* firstPersonCamera;
};

struct NLStreamingManager {
    void* vtable;
    uint8_t index;
    unsigned char reserved[19];
    uint32_t initialFrame, loadedClientFrame, loadedServerFrame;
    unsigned char reserved2[144];
    uint64_t streamingUnit;
    NLVector objects;
};

struct NLLoadFilter {
    int mode; // 0: all, 1: exclude IDs, 2: include IDs
    const NLVector* networkIDs;
    bool propagate;
};

struct NLStreamingPositions {
    void* vtable;
    void* networkStateVtable;
    unsigned char reserved[32];
    NLVector positions;
    unsigned char reserved2[32];
    volatile char sourcesLock;
    unsigned char reserved3[7];
    NLVector sourceEntities;
    NLVector rendererPositions;
};

struct NLWorldFacade {
    unsigned char reserved[152];
    NLVector predictedComponents;
    unsigned char reservedPrediction[120];
    NLStreamingManager* managers[256]; // heterogeneous; check the vtable before reading streamingUnit
    unsigned char reserved2[8];
    uint32_t frameCapacity;
    unsigned char padding[4];
    uint32_t* frameNumbers;
    uint32_t latestFrame;
    unsigned char reservedFrames[268];
    uint8_t worldManagerID;
    unsigned char reserved3[8160];
    bool baselineLock;
};

struct NLManagerMask {
    uint64_t bits[4];
};

struct NLPeerFrames {
    uint32_t acknowledged;
    uint32_t reliablePending;
    unsigned char reserved[160];
    uint32_t inputFrame;
    unsigned char reserved2[4];
    NLManagerMask enabled;
    NLManagerMask needsInitialFrame;
};

struct NLStream {
    unsigned char reserved[296];
    unsigned char* data;
    size_t capacity;
    unsigned char* cursor;
    unsigned char reserved2[8];
    size_t written;
};

struct NLNetworkClient {
    unsigned char reserved[1080];
    void* connection;
};

struct NLNetworkServer {
    unsigned char reserved[984];
    void* connection;
};

struct NLMultiplayerServer {
    void* vtable;
    unsigned char reserved[272];
    NLWorldFacade stateFacade;
    NLNetworkServer* networkServer;
    unsigned char reserved2[48];
    NLPeerFrames peers[64];
    NLStream framePacket;
    NLStream messagePacket;
    uint32_t tick;
    unsigned char reserved3[656];
    uint32_t sendInterval;
};

struct NLMultiplayerClient {
    void* vtable;
    unsigned char reserved[128];
    NLWorldFacade stateFacade;
    NLNetworkClient* networkClient;
    unsigned char reserved2[0x2d84 - 0x2ac8];
    uint32_t minimumFrames;
    unsigned char reserved3[8];
    uint32_t pendingFrame;
    uint32_t appliedFrame;
    uint32_t inputFrame;
    unsigned char reserved4[4];
    bool frameReady;
    unsigned char reserved5[3];
    uint32_t receivedCount;
    uint32_t latestReceived;
    uint32_t localFrame;
    uint64_t lagWriteIndex;
    uint64_t lagReadIndex;
    int32_t lagSamples[8];
    unsigned char reserved6[0x3010 - 0x2de0];
    NLBoolCallback onConnect;
    NLCallback onDisconnect;
};

struct NLJobHandle {
    void* job;
    uint64_t token;
};

struct NLBonsaiManager {
    unsigned char reserved[80];
    NLJobHandle pendingJob;
};

struct NLGameWindow {
    unsigned char reserved[112];
    void* appWindow;
    unsigned char reserved2[35];
    bool hasFocus;
};

struct NLResourceHandler {
    void* vtable;
    NLVector pageResources;
};

struct NLPageResourceEntry {
    NLPath path;
    uint64_t streamedID;
    size_t offset, length;
};

struct NLPageResource {
    unsigned char reserved[144];
    int state;
    unsigned char reserved2[28];
    NLPath document;
    NLVector files;
    unsigned char* data;
};

struct NLUISystem {
    void* vtable;
    void* coherentSystem;
    unsigned char reserved[16];
    NLResourceHandler* resources;
    unsigned char reserved2[73];
    bool refreshViews;
};

struct NLSoundManager {
    unsigned char reserved[76];
    float globalParameter;
    float secondParameter;
    uint32_t frameIndex;
    float previousWorldTime;
};

struct NLBaseFile;

struct NLFileArchive {
    void* vtable;
    NLPath path;
    NLVector entries;
    unsigned char reserved[8];
    bool borrowsFile;
    unsigned char reserved2[7];
    NLBaseFile* file;
};

struct NLFileMethods {
    void* reserved[3];
    size_t (*size)(NLBaseFile*);
    void* reserved2;
    void (*read)(NLBaseFile*, void*, size_t);
    void* reserved3;
    void (*seek)(NLBaseFile*, int64_t, int);
};

struct NLBaseFile {
    NLFileMethods* methods;
};

struct NLBufferedMemoryFile {
    NLBaseFile base;
    NLPath name;
    unsigned char reserved[8];
    char* bytes;
    size_t capacity;
    char* cursor;
    size_t length;
};

struct NLUIGTRequest;
struct NLUIGTResponse;

struct NLUIGTRequestMethods {
    void* reserved;
    const char* (*url)(NLUIGTRequest*);
};

struct NLUIGTResponseMethods {
    void* reserved;
    void (*status)(NLUIGTResponse*, unsigned int);
    void (*length)(NLUIGTResponse*, size_t);
    void* reserved2[2];
    void (*write)(NLUIGTResponse*, const void*, size_t);
    void* image;
    void (*finish)(NLUIGTResponse*);
    void (*fail)(NLUIGTResponse*);
    void (*release)(NLUIGTResponse*);
};

struct NLUIGTRequest {
    NLUIGTRequestMethods* methods;
};

struct NLUIGTResponse {
    NLUIGTResponseMethods* methods;
};

static_assert(sizeof(NLLevelName) == 160 && sizeof(NLNetworkAddress) == 168);

static_assert(sizeof(NLShieldObject) == 80 && offsetof(NLShieldAbility, heldObjects) == 520);
static_assert(sizeof(NLShieldRock) == 48 && offsetof(NLShieldAbility, rockPool) == 1016);
static_assert(offsetof(NLGfxGraphInstance, graphEnabled) == 48 && offsetof(NLHudDeathPin, showDeath) == 112);
static_assert(offsetof(NLHealthModel, criticalHealth) == 98 && offsetof(NLHealthModel, lowHealth) == 99);
static_assert(offsetof(NLEntity, flags) == 44 && offsetof(NLCharacterMeshState, resourceID) == 368);
static_assert(offsetof(NLCharacterMeshState, currentWorld) == 64 && offsetof(NLCharacterMeshState, previousWorld) == 80);
static_assert(sizeof(NLPropBodyBones) == 24 && offsetof(NLPropCollisionState, mapping) == 64);
static_assert(offsetof(NLCharacterMeshInstance, renderObject) == 168);
static_assert(offsetof(NLDynamicCollision, visible) == 156 && offsetof(NLDynamicCollision, subMesh) == 168);
static_assert(offsetof(NLDynamicCollision, setFlagsPin) == 180 && offsetof(NLDynamicCollision, currentBones) == 256);
static_assert(offsetof(NLDynamicCollision, visibleBones) == 320 && offsetof(NLDynamicCollision, setBonesPin) == 360);

static_assert(sizeof(NLStateMachine) == 280 && offsetof(NLInGameState, hud) == 736);
static_assert(sizeof(NLWorldUpdateLogic) == 72 && offsetof(NLWorldUpdateLogic, tickInterval) == 40);
static_assert(offsetof(NLWorldUpdateLogic, stepStatus) == 48 && offsetof(NLWorldUpdateLogic, stepCount) == 68);

static_assert(offsetof(NLHudPage, inputEnabled) == 278 && offsetof(NLHudPage, conversationActive) == 520);
static_assert(offsetof(NLHudPage, weaponModel) == 312 && offsetof(NLHudWeaponModel, aiming) == 124);
static_assert(sizeof(NLHUDAbilityResource) == 12 && offsetof(NLHudPage, abilityModel) == 344);
static_assert(offsetof(NLHudAbilityModel, data) == 16 && offsetof(NLHudAbilityModel, resource) == 40);
static_assert(offsetof(NLAbilityResourceState, maximum) == 360 && offsetof(NLAbilityResourceState, deficit) == 386);
static_assert(offsetof(NLPlayerStatus, publishedMode) == 764 && offsetof(NLPlayerStatus, overrideMode) == 800);
static_assert(offsetof(NLStreamingPositions, sourceEntities) == 112 && offsetof(NLStreamingPositions, rendererPositions) == 136);
static_assert(sizeof(NLPageResourceEntry) == 312 && offsetof(NLPageResource, data) == 488);
static_assert(sizeof(NLHUDWeaponData) == 40 && offsetof(NLHudWeaponModel, weaponData) == 80);
static_assert(offsetof(NLHudWeaponModel, reticle) == 128 && sizeof(NLHudWeaponModel) == 160);

static_assert(offsetof(NLGameInventory, equippedID) == 704 && offsetof(NLItemState, holder) == 104);
static_assert(offsetof(NLGameWeaponState, dropped) == 825 && offsetof(NLGameWeaponState, dropPending) == 827);
static_assert(offsetof(NLGameInventory, scriptHolstered) == 136 && offsetof(NLDamageReceiver, lastReport) == 48);
static_assert(offsetof(NLGameInventory, playerMode) == 560 && offsetof(NLGameInventory, weaponHolstered) == 720);

static_assert(offsetof(NLPreplacedEncounter, characters) == 160 && offsetof(NLPreplacedEncounter, active) == 210);
static_assert(offsetof(NLEncounterSpawner, encounterIndex) == 384 && offsetof(NLEncounterSpawner, activationBlocked) == 401);

static_assert(offsetof(NLHealthModel, minimumRegenFraction) == 132 && offsetof(NLGameHealth, maxRegenFraction) == 200);
static_assert(offsetof(NLAbilityReceiver, beingHealed) == 320 && offsetof(NLItemState, equippedOutput) == 76);
static_assert(offsetof(NLTransformComponent, parentHandle) == 376 && offsetof(NLLoadFilter, propagate) == 16);
static_assert(offsetof(NLStreamingManager, loadedClientFrame) == 32 && offsetof(NLHudPage, modelsBound) == 276);
static_assert(offsetof(NLHudPage, reticleModel) == 352 && offsetof(NLHudPage, health) == 544);
static_assert(offsetof(NLHudWeaponModel, weaponInput) == 72 && offsetof(NLWeaponInputState, aiming) == 612);

static_assert(offsetof(NLLocalServerRunner, started) == 0x268 && offsetof(NLLocalServerRunner, stopped) == 0x280);
static_assert(offsetof(NLMainMenuState, sessionPending) == 728);
static_assert(offsetof(NLMainMenuPage, menuMode) == 696);
static_assert(sizeof(NLGameUIPage) == 216 && offsetof(NLMainMenuPage, graphicsModel) == 920);
static_assert(offsetof(NLGameUIPage, fadeMode) == 192 && offsetof(NLHudPage, deathVisible) == 277);
static_assert(offsetof(NLMainMenuPage, interfaceModel) == 2016 && offsetof(NLMainMenuPage, profileName) == 2296);
static_assert(sizeof(NLPage) == 176 && offsetof(NLPage, bindings) == 56);
static_assert(offsetof(NLPage, updating) == 41 && offsetof(NLPage, resourceGroups) == 152);
static_assert(offsetof(NLGameClient, ui) == 624 && offsetof(NLGameClient, inputController) == 768);
static_assert(offsetof(NLLobbyPage, menuMode) == 416);
static_assert(offsetof(NLLobbyState, playerNames) == 208 && offsetof(NLLobbyState, gameMode) == 552);

static_assert(offsetof(NLLoadingState, parameters) == 32 && offsetof(NLLoadingState, finished) == 544);
static_assert(offsetof(NLWorldLoader, loadedWorld) == 1984 && offsetof(NLWorldLoader, progress) == 2012);
static_assert(offsetof(NLWorldLoader, episode) == 1216 && offsetof(NLWorldLoader, episodeUnloaded) == 144);
static_assert(offsetof(NLWorld, episodes) == 864 && offsetof(NLEpisodeManager, currentEpisode) == 336);
static_assert(offsetof(NLWorld, transport) == 848 && offsetof(NLWorld, objectBatches) == 944);
static_assert(offsetof(NLEpisodeAction, saveSlot) == 200);

static_assert(sizeof(NLSessionParameters) == 584 && sizeof(NLServerPlayer) == 120);
static_assert(offsetof(NLClientSession, serverAddress) == 984 && offsetof(NLClientSession, avatarSelectionFinished) == 1969);
static_assert(offsetof(NLClientSession, serverRPC) == 1256 && offsetof(NLClientSession, controller) == 1904);
static_assert(offsetof(NLClientController, avatarID) == 128 && offsetof(NLEntity, networkUpdateState) == 16);
static_assert(offsetof(NLComponent, networkUpdateState) == 16 && offsetof(NLComponent, owner) == 40);

static_assert(sizeof(NLCharacterInputFrame) == 104 && offsetof(NLCharacterInputFrame, cameraRotation) == 72);
static_assert(offsetof(NLPhysicsController, capsule) == 96 && offsetof(NLPxControllerMethods, getContactOffset) == 96);
static_assert(offsetof(NLControllerShape, height) == 160 && offsetof(NLPhysicsController, velocity) == 64);
static_assert(sizeof(NLPxCapsule) == 12 && sizeof(NLPxPose) == 28 && sizeof(NLPxSweepHit) == 64);
static_assert(sizeof(NLPhysicsQueryHit) == 72 && offsetof(NLPhysicsQueryHit, contactNormal) == 60);

static_assert(offsetof(NLGameClientController, input) == 976 && offsetof(NLGameClientController, history) == 1096);
static_assert(offsetof(NLGameServerController, waitingForInput) == 168 && offsetof(NLGameServerController, inputBufferTarget) == 172);
static_assert(offsetof(NLGameServerController, queuedInputs) == 192);
static_assert(offsetof(NLGameServerController, input) == 1024 && offsetof(NLGameServerController, publishedInput) == 1128);
static_assert(offsetof(NLCharacterInputState, aiming) == 212 && offsetof(NLCharacterInputState, camera) == 480);
static_assert(offsetof(NLTransformComponent, world) == 192 && offsetof(NLTransformComponent, previousWorld) == 272);
static_assert(offsetof(NLTransformComponent, teleportSequence) == 384 && offsetof(NLTargetSelector, aimDirection) == 208);
static_assert(offsetof(NLTargetSelector, targetID) == 248 && offsetof(NLTargetSelector, hasTarget) == 289);

static_assert(offsetof(NLGameHealth, dead) == 176 && offsetof(NLGameHealth, health) == 236 && offsetof(NLEntity, archetypeID) == 136);
static_assert(sizeof(NLRespawnEntry) == 32 && offsetof(NLDeathManagerState, spawnTransforms) == 144);
static_assert(sizeof(NLScoreEntry) == 76 && offsetof(NLLeaderboardState, entries) == 108);
static_assert(sizeof(NLLayerRecord) == 216 && offsetof(NLLayerRecord, layerID) == 168);
static_assert(offsetof(NLWorld, layers) == 872 && offsetof(NLTargetSelector, aimPosition) == 112);
static_assert(offsetof(NLDeathmatchRules, spawnTransforms) == 264 && offsetof(NLSurvivalRules, spawnTransforms) == 72);
static_assert(offsetof(NLModeState, players) == 96 && offsetof(NLDeathmatchRules, scores) == 280);
static_assert(offsetof(NLSurvivalRules, showLeaderboard) == 88 && offsetof(NLDamageReport, dead) == 124);

static_assert(offsetof(NLLaunchObject, propHandle) == 464 && offsetof(NLLaunchObject, character) == 488);
static_assert(offsetof(NLLaunchAbility, launchObjects) == 344 && offsetof(NLLaunchAbility, primaryObject) == 368);
static_assert(offsetof(NLDynamicCollision, renderWorld) == 208 && offsetof(NLDynamicCollision, package) == 512);
static_assert(offsetof(NLCollisionPackage, bodies) == 272 && offsetof(NLRigidBody, bodyIndex) == 168);
static_assert(offsetof(NLCollisionPackage, inScene) == 74 && offsetof(NLCollisionPackage, owner) == 80);
static_assert(offsetof(NLCollisionPackage, bodyChunkOffsets) == 24 && offsetof(NLCollisionPackage, chunks) == 48);
static_assert(offsetof(NLDynamicCollision, wantsInScene) == 0x209);

static_assert(offsetof(NLServerSession, players) == 1768 && offsetof(NLGameClient, sessionCreated) == 920);
static_assert(offsetof(NLGameClient, disconnectRequested) == 953 && offsetof(NLSessionManager, sessionActive) == 184);
static_assert(offsetof(NLServerLoadingState, hostFinished) == 536 && offsetof(NLFileArchive, borrowsFile) == 328);
static_assert(offsetof(NLStartupOptions, resizable) == 0x1F6 && offsetof(NLStartupOptions, alwaysInFocus) == 0x407);
static_assert(offsetof(NLOutfitState, outfits) == 80 && sizeof(NLOutfitDefinition) == 376);

static_assert(offsetof(NLMultiplayerClient, networkClient) == 10944);
static_assert(offsetof(NLMultiplayerClient, onConnect) == 0x3010 && offsetof(NLMultiplayerClient, latestReceived) == 0x2da8);
static_assert(offsetof(NLGlobalIDMap, entries) == 0x58 && offsetof(NLGlobalIDMap, writerThread) == 0x4068);
static_assert(sizeof(NLPeerFrames) == 240 && offsetof(NLMultiplayerServer, framePacket) == 26504);
static_assert(offsetof(NLWorldFacade, latestFrame) == 2368 && offsetof(NLMultiplayerServer, sendInterval) == 27836);
static_assert(offsetof(NLEntity, components) == 104 && sizeof(NLBufferedMemoryFile) == 336);
