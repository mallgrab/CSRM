"""Apply the LAN plugin's recovered layouts and symbols with IDA 9.3 idalib.

Run once per module: python Multiplayer/ida/annotate.py Control_DX11.exe --apply
Without --apply the same checks and edits run in memory and are discarded.
Use --findings to update an already annotated Dump database with the recent findings only.
"""
import argparse
from contextlib import contextmanager
from pathlib import Path
import re

import idapro
import ida_bytes
import ida_funcs
import ida_hexrays
import ida_loader
import ida_name
import ida_nalt
import ida_typeinf
import ida_ua
import idautils
import idc


MULTIPLAYER = Path(__file__).resolve().parents[1]
DUMP = MULTIPLAYER.parent / "Dump"
EXE = "Control_DX11.exe"
CORE = "coregame_rmdwin7_f.dll"
UI = "ui_rmdwin7_f.dll"
NET = "network_rmdwin7_f.dll"
RL = "rl_rmdwin7_f.dll"
AI = "bonsai_rmdwin7_f.dll"
PHYS = "physics_rmdwin7_f.dll"
PUPPET = "puppet_rmdwin7_f.dll"
INPUT = "input_rmdwin7_f.dll"
INPUT_MD5 = {
    EXE: "8cc8850680c5914ce7ff5e73895b40c1", CORE: "320f4b7e9cd27d8efb1d193012468f11",
    UI: "1fcb4e635fa4b2a83b34218757c0fad8", NET: "6b749a917a47c8a5bbe5cafba11ca076",
    RL: "00e77c6c1c5413ef1b6630b2e5fa9bd2", AI: "dd8418eab3d3e81aa7d217c20da5f1ee",
    PHYS: "2f63725128414bd7fb693cf24f98a9c9",
    PUPPET: "b1df1e8c6223bd2c78e35c0e2c92fcb1",
    INPUT: "b7d5cc77e86752c49d9b100c165cfddf",
}
# Read the PE export tables in the fingerprinted images. In the rebased
# coregame and RL databases the IDA entry ordinals retain old addresses.
EXPORT_DIRECTORIES = {CORE: 0x73ECE0, UI: 0x126700, NET: 0xCAC80, RL: 0x2F4BC0, AI: 0x566340,
                      PHYS: 0x17A220, INPUT: 0x10990}
EXISTING_NAMES = {EXE: {0x1111108: "CharacterManagerAndFriends", 0x1111110: "CharacterManagerCurrent"}}

# Additional prefixes used in the disassembly but not dereferenced by the DLL.
ANALYSIS_TYPES = """
struct NLJumpPoint {
    NLComponent component; unsigned char reserved[8]; void *content; NLTransform *placement;
};
struct NLViewRecord {
    void *vtable; unsigned int index; unsigned char reserved[4]; NLPage *page; void *resource;
    unsigned int resourceGroup; unsigned char reserved2[4]; void *view; bool draw; unsigned char reserved3[3]; unsigned int frameFence;
};
struct NLResponseCleanup { void *vtable; NLUIGTResponse *response; };
struct NLBinding { int kind; unsigned char reserved[4]; NLString64 name; unsigned char reserved2[8]; NLEventHandler *handler; void *handle; };
struct NLString32 { NLString string; char storage[32]; };
struct NLServerLobbyState { NLServerState state; NLServerSession *session; };
struct NLStateMachineState { void *vtable; NLStateMachine *machine; };
struct NLSplashState {
    NLClientState state; int signInState; unsigned char reserved; bool swapEnterAndCancel;
    unsigned char reserved2[2]; int gamepadID; bool advanceRequested; unsigned char reserved3[3]; NLGameUIPage *page;
};
struct NLProfileBinding { NLString64 *profileName; void *view; uint64_t handle; };
struct NLAvatarAssignment { NLClientController *controller; const bool *singlePlayer; };
struct NLDeferredAvatarCallback { void *vtable; NLAvatarAssignment assignment; };
struct NLUpdateObjectState {
    void *vtable; unsigned int networkID; unsigned char reserved[4];
    unsigned char networkUpdateState; unsigned char reserved2[7]; uint64_t globalID;
};
struct NLComponentBase { void *vtable; NLUpdateObjectState *state; };
struct NLEntityMethods {
    void *reserved[71]; void (*setClientSidePrediction)(NLEntity *entity, bool enabled);
};
struct NLGameClientMethods { void *reserved[4]; void (*update)(NLGameClient *client, float deltaTime); };
struct NLAnimationResource { unsigned char reserved[224]; unsigned int versionHash; };
struct NLMixerVariables { const unsigned int *nameHashes; size_t hashCount; void *variables; size_t variableCount; };
struct NLAnimationMixer {
    unsigned char reserved[32]; NLMixerVariables *variables; unsigned char reserved2[8];
    uint64_t *stateWords; size_t requiredStateWords; unsigned char reserved3[136];
    NLTransform *outputPose; unsigned char reserved4[280]; NLAnimationResource *resource;
};
struct NLAnimationSystemState {
    NLComponent component; unsigned char reserved[304]; NLAnimationMixer *mixer; unsigned char reserved2[80];
    NLVector stateStorage; unsigned int versionHash, pruneIndex; bool hasServerUpdated;
};
struct NLBonePoseBuffer { NLTransform *bones; unsigned char reserved[16]; };
struct NLBoneStorage {
    unsigned int boneCount; int current, previous; unsigned char reserved[4];
    NLBonePoseBuffer poses[2]; void *skeleton; void *debugNames;
};
struct NLAnimationSystemComponent {
    void *vtable; NLAnimationSystemState *state; unsigned char reserved[24];
    NLAnimationResource *resource; NLAnimationMixer *mixer; void *evaluator; void *controlParameters;
    unsigned char reserved2[128]; NLBoneStorage **bones;
};
struct NLStateStorage { unsigned int id; unsigned char reserved[4]; NLStateMachineState *state; unsigned char reserved2[32]; };
struct NLRenderState {
    unsigned char reserved[24]; void *renderer; unsigned char reserved2[8]; bool frameOpen;
    unsigned char reserved3; bool suppressUIUpdate;
};
struct NLResourceBatch { int count; unsigned char reserved[4]; int state; int priority; void *resources; };
struct NLPageBatchEntry { unsigned int group; unsigned char reserved[4]; NLResourceBatch *batch; };
struct NLViewVisibilityCommand { NLUISystem *system; bool visible; unsigned char reserved[7]; void *view; };
struct NLViewFrameCommand { NLUISystem *system; void *view; unsigned int viewFence, systemFence; };
struct NLBeginFrameCommand { NLRenderState *render; uint64_t frame; };
struct NLAnimationPreviewState { NLClientState state; unsigned char reserved[8]; NLWorldUpdateLogic *logic; };
struct NLLoadingJumpPointState { NLClientState state; NLWorldUpdateLogic *logic; };
struct NLMenuOptions { bool pause, saveAvailable, showAttract, demo, developer, missionSaves; };
struct NLModelField { void *vtable; const char *name; bool enabled; unsigned char reserved[7]; int offset; };
struct NLItemBoneAttachment {
    NLComponent component; unsigned char reserved[16];
    const NLTransform *currentWorld; uint64_t currentWorldPin;
    const NLTransform *previousWorld; uint64_t previousWorldPin;
    NLBoneStorage **boneStorage; uint64_t boneStoragePin;
    const void *visibilityStorage; uint64_t visibilityStoragePin;
    NLBoneStorage **ownBones; uint64_t ownBonesPin;
    const void *ownVisibility; uint64_t ownVisibilityPin;
    const uint32_t *holderHandle; unsigned char reserved2[24];
    NLTransform modelTransform; unsigned char reserved3[16];
    float shellPosition[4]; unsigned char reserved4[16]; float nozzlePosition[4];
};
struct NLInventoryUIModel {
    unsigned char reserved[268]; int propertyThreshold; bool hasPlayer;
    unsigned char reserved2[7]; NLEntity *player; NLGameInventory *inventory;
};
struct NLHudTrialModel { NLVector trials; bool refresh; };
struct NLInputFrameBuffer {
    unsigned char reserved[129]; unsigned char frameCount; unsigned char reserved2[6];
    NLStream writeStream, readStream; unsigned int framesRead;
};
struct NLCameraMatrix { float axis[3][3], position[3]; };
struct NLMeshState {
    NLComponent component; unsigned char reserved[16]; const NLTransform *currentWorld;
    unsigned char reserved2[8]; const NLTransform *previousWorld; unsigned char reserved3[272]; bool renderEnabled;
};
struct NLMeshComponent {
    void *vtable; NLMeshState *state; unsigned char reserved[96]; NLCameraMatrix localToWorld;
    unsigned char reserved2[8]; void *renderObject;
};
struct NLTimelineState {
    NLComponent component; unsigned char reserved[40]; void *timeline; unsigned char reserved2[396];
    float frameRate; unsigned char reserved3[32]; void *trackStorage; NLVector tracks;
    unsigned char reserved4[8]; NLVector markerFrames;
};
struct NLTimelineTrack { void *eventStorage; NLVector events; unsigned char reserved[8]; void *content; NLTimelineState *timeline; };
struct NLTimelineEvent {
    void *vtable; int startFrame, frameCount; unsigned char reserved[8]; void *content; NLTimelineTrack *track;
};
struct NLDialogueTimelineEvent {
    NLTimelineEvent event; unsigned char reserved[8]; uint64_t dialogueID; unsigned char lineReference[24];
    unsigned int speakerHandle;
};
struct NLSubtitleLine {
    unsigned short *text; unsigned int inlineCapacity, capacity, length; unsigned char reserved[4];
    unsigned short *inlineBuffer; unsigned short storage[128]; float startSeconds, endSeconds;
};
struct NLDialogueLine { unsigned char reserved[8]; const char *stringID; unsigned char reserved2[168]; NLVector timedLines; };
struct NLPhysXScene;
struct NLPhysicsScene { NLPhysXScene *primary, *secondary; };
struct NLDynamicSpawner { void *vtable; int networkRole; unsigned char reserved[20]; NLVector spawned, pending; };
struct NLFlowType { unsigned char reserved[12]; unsigned int firstPin, pinCount; };
struct __declspec(align(16)) NLVec4 { float x, y, z, w; };
struct NLPxGeometry { int type; };
struct NLPhysicsQueryFilter { int layer, group; unsigned char reserved[8]; void *ignoreCallback; };
struct NLControllerCallback { void *vtable; NLPhysicsController *controller; };
struct NLLeaderboard { void *vtable; NLLeaderboardState *state; unsigned char reserved[200]; bool changed; };
struct __declspec(align(16)) NLDamageEvent {
    uint64_t source; float damage; unsigned char padding[4];
    NLTransform shotTransform, hitTransform; float shotOrigin[4]; int type, bodyPartGroup;
    unsigned char hitFlags, material; unsigned char reserved[2]; int surface, weaponType, weaponForm;
    bool forwarded; unsigned char reserved2[3]; unsigned int weaponHandle;
    NLComponent *rigidBody; int hitIndex; bool bypassFilter, killingDamage;
};
struct NLFactionEntry { int faction; float damageMultiplier, priorityMultiplier; };
struct NLFactionTable { unsigned char reserved[16]; NLVector byFaction[10]; };
struct NLFactionUtility { NLComponent component; unsigned char reserved[8]; NLFactionTable *content; };
struct NLContentReader { unsigned char reserved[816]; int version; unsigned char reserved2[20]; void *stream; };
struct NLSurvivalContent { unsigned char reserved[40]; int minimumPlayers; };
struct NLPreplacedComponent { void *vtable; NLPreplacedEncounter *state; };
struct NLItemBoneUpdater {
    void *vtable; NLItemBoneAttachment *state; unsigned char reserved[16];
    int parentBone, weaponBone, secondaryBone; unsigned char reserved2[4]; NLVector boneMapping;
};
struct NLWeaponRayAction {
    NLComponent component; unsigned char reserved[8]; void *content;
    unsigned char reserved2[72]; NLVector shots; unsigned char reserved3[96];
    const NLVec4 *raySource; unsigned char reserved4[8]; const NLVec4 *effectSource;
};
struct NLWeaponAnimationInput {
    void *vtable; NLComponent *state; unsigned char reserved[16];
    unsigned short parameterIndices[21]; unsigned char reserved2[6]; void **controlParameters;
    unsigned char reserved3[120]; const bool *aim;
    unsigned char reserved4[136]; const uint64_t *equippedID;
    unsigned char reserved5[40]; bool serverShot, clientShot; unsigned char reserved6[2];
    float shotAge; uint64_t cachedEquippedID; unsigned char reserved7[9]; bool weaponSwitched;
};
struct NLGameWeapon { void *vtable; NLGameWeaponState *state; };
struct NLStreamingLayerData { unsigned char reserved[32]; unsigned short fileReadyBits; };
struct NLStreamingLayer {
    unsigned char reserved[144]; int role; unsigned char padding[4];
    NLStreamingLayerData *data; int state;
};
struct NLExplosionRequest {
    int kind; unsigned int sourceHandle; unsigned char reserved[60];
    NLVec3 origin; unsigned char reserved2[8]; float radius;
    unsigned char reserved3[196];
};
struct NLExplosionSystem {
    unsigned char reserved[232]; NLExplosionRequest *requests; unsigned int count, capacity;
};
struct NLSphereCheck { void *vtable; NLVec3 center; float radius; };
struct NLInputX86 {
    unsigned char reserved[10]; unsigned short currentKeys[256];
    unsigned char reserved2[4]; unsigned short previousKeys[256];
};
"""

FINDINGS_SIGNATURES = {
    EXE: """
0830B0 void Shield_throwHeldBodies(NLShieldAbility *shield)
083530 void Shield_updateGather(NLShieldAbility *shield)
084410 void* Shield_gatherBody(NLShieldAbility *shield, unsigned int bodyHandle, NLRigidBody *body)
0CFEB0 void Melee_onImpactAnimationEvent(void *melee)
1413C0 bool GameEvent_dispatchParticleOrLight(void *event, NLEntity *owner)
1773A0 void Explosion_submit(const NLExplosionRequest *request)
2EE300 bool EpisodeManager_isStreamingReady(const NLEpisodeManager *manager)
31D6A0 NLFlowType* WeaponAnimationInput_getFlowNodeType(void)
31EEE0 void WeaponAnimationInput_writeParameters(NLWeaponAnimationInput *input)
371270 uintptr_t PointLight_create(void *lights, unsigned int name, NLEntity *owner, float fadeIn, float duration, float fadeOut, float intensity, const float *color, float radius, float range, bool flag, bool attach, int bone, const void *transform, bool effect)
3B80A0 void GameWeaponComponentState_applyDroppedState(NLGameWeaponState *state, bool dropped)
3B9C00 void GameWeaponComponentState_onEquippedChanged(NLGameWeaponState *state)
3BA210 void GameWeapon_updateAuthority(NLGameWeapon *weapon, float deltaTime)
3D5DA0 void ExplosionSystem_enqueue(NLExplosionSystem *system, const NLExplosionRequest *request)
5029C0 void StreamingLayer_update(NLStreamingLayer *layer, void *loadContext, unsigned char updateEntities, unsigned char flags)
5E5530 NLGameWeaponState* GameWeapon_resolveEquippedComponent(const uint64_t *entityID)
""",
    PHYS: """
055BD0 size_t findRigidBodiesWithinSphere(NLPhysicsScene *scene, const NLVec3 *center, float radius, unsigned int *handles, size_t capacity, int layerMask)
""",
    CORE: """
0DCA10 bool GameHelper_hasFiringLOSToPositionWithResult(NLEntity *owner, const NLVec4 *from, const NLVec4 *to, bool option, const uint64_t *ignore, NLPhysicsScene *scene, NLPhysicsQueryHit *hit, bool last)
1AD9A0 size_t SphereCheck_findRigidBodies(const NLSphereCheck *query, int role, unsigned int *handles, size_t capacity, int layerMask)
""",
    INPUT: """
5FC0 float InputManager_readRawAnalog(void *manager, int action, bool repeated)
6100 bool InputManager_readDigital(void *manager, int action, bool repeated)
61C0 bool InputManager_readDigitalInternal(void *manager, int action, bool repeated)
62A0 bool InputManager_readKeyboard(void *manager, int action, int controlType)
6540 float InputManager_readKeyboardAnalogue(void *manager, int action)
0A380 void InputX86_update(NLInputX86 *input)
""",
}

FINDINGS_IMPORTS = {EXE: {0xCDB138: (CORE, 0x0DCA10)}}

# Functions with retail exports retain their decorated names. For the EXE
# the names below describe the unexported methods at their actual entries.
SIGNATURES = {
    EXE: """
0651A0 NLLevelName* InplaceString128_fromText(NLLevelName *result, const char *text)
098290 void Delegate_addListener(NLDelegate *event, const NLCallback *listener)
07BA80 void GameHealthComponentState_setNormalizedHealth(NLGameHealth *health, float normalized)
110540 void CharacterManager_registerCharacter(NLCharacterManager *manager, NLEntity *avatar, unsigned char flags)
24CF50 void ClientPlayerController_collectInput(NLGameClientController *controller, unsigned int frameIndex)
24D0B0 NLCharacterInputFrame* GameCharacterInputFrame_copy(NLCharacterInputFrame *target, const NLCharacterInputFrame *source)
24D1A0 void ClientPlayerController_serializeInput(NLGameClientController *controller, NLStream *packet)
24D270 void ClientPlayerController_clearPublishedInput(NLGameClientController *controller)
24D690 void ClientPlayerController_connectAvatarInput(NLGameClientController *controller, NLEntity *avatar, bool singlePlayer)
24D7B0 void ClientPlayerController_disconnectAvatarInput(NLGameClientController *controller)
2C7F00 void GameHealthModel_setNormalized(NLHealthModel *model, float normalized)
2903D0 NLDialogueTimelineEvent* DialogueTimelineEvent_construct(NLDialogueTimelineEvent *event, NLTimelineTrack *track, const void *definition)
290CA0 void DialogueTimelineEvent_collectSubtitleMarkers(NLDialogueTimelineEvent *event)
32B290 unsigned int GameCharacterInputComponentState_getTypeID(void)
336860 void GameCharacterInputFrame_readBindings(void *inputSource, NLCharacterInputFrame *frame, unsigned int inputIndex)
345050 void GameHealthComponentState_kill(NLGameHealth *health)
346A20 void GameHealthComponentState_publishHealth(NLGameHealth *health)
346F80 void GameHealthComponentState_onDeath(NLGameHealth *health)
33E5E0 float GameDamageReceiver_getFactionMultiplier(NLDamageReceiver *receiver, NLEntity *victim, const uint64_t *sourceID)
33F260 float GameDamageReceiver_applyDamage(NLDamageReceiver *receiver, const NLDamageEvent *damage)
3542E0 void GameInventory_registerFlowPins(void)
358270 void GameInventory_setScriptHolstered(NLGameInventory *inventory, bool holstered, bool skipTimer)
359780 void GameInventory_updateHolstered(NLGameInventory *inventory)
3978E0 void GameRayCastDamageAction_registerPins(void)
399480 void GameRayCastDamageAction_fire(NLWeaponRayAction *action, unsigned int shooterHandle, const NLVec4 *target, float spread, float charge)
39A520 void GameRayCastDamageAction_applyHit(NLWeaponRayAction *action, unsigned int shooterHandle, const NLVec3 *origin, const NLVec3 *end, const NLPhysicsQueryHit *hit, float damage, float charge, bool penetrated, float parentHealth)
349C70 void GameDamage_applyWeaponHit(NLEntity *source, NLEntity *victim, NLEntity *body, float damage, const NLTransform *shot, const NLTransform *impact, const NLVec4 *origin, int damageType, int impactType, bool penetrated, unsigned char hitFlags, unsigned char material, int surface, int weaponType, int weaponForm, unsigned int weaponHandle)
4D2760 void PreplacedEncounter_activate(NLPreplacedEncounter *encounter, bool respawnOnComplete, bool completeWhenEmpty)
4D2850 void PreplacedEncounter_stop(NLPreplacedEncounter *encounter)
4D2A80 void PreplacedEncounter_updateCharacter(NLPreplacedEncounter *encounter, NLEntity *character, bool registered, bool active, bool excluded, bool *removed)
4D3010 unsigned int PreplacedEncounter_refreshCharacters(NLPreplacedEncounter *encounter)
4D3150 void PreplacedEncounter_update(NLPreplacedComponent *component)
2D0040 void EncounterSpawner_activate(NLEncounterSpawner *spawner, int encounterIndex)
00F750 void FactionUtility_registerFlowPins(void)
128760 float FactionUtility_getDamageMultiplier(NLFactionUtility *utility, int victimFaction, int sourceFaction)
1287C0 float FactionUtility_getPriorityMultiplier(NLFactionUtility *utility, int observerFaction, int targetFaction)
128820 const NLVector* FactionUtility_getMultipliers(const NLFactionUtility *utility, int faction)
4C9C80 void PlayerDeathManager_registerFlowPins(void)
4CE7C0 void PlayerStatus_setScriptMode(NLPlayerStatus *status, int mode)
4CE990 void PlayerStatus_setOverrideMode(NLPlayerStatus *status, int mode, bool enabled)
3A9E30 void GameUIPage_updateFade(NLGameUIPage *page, float deltaTime)
433080 void MultiplayerClient_loadInterpolatedWorld(NLMultiplayerClient *client)
433400 void MultiplayerClient_restorePredictedObjects(NLMultiplayerClient *client)
4B8830 void PlayerCamera_updateTransformAndTarget(NLPlayerCameraRig *rig, float deltaTime, NLCameraMatrix *camera)
4BA740 void PlayerCamera_disconnectForDeath(void)
4CA930 void PlayerDeathManager_onPlayerDied(NLDeathManagerState *manager, NLEntity *avatar)
4CAA70 void PlayerDeathManager_bindSession(NLDeathManagerState *manager)
4CAAD0 bool PlayerDeathManager_tryRespawn(NLDeathManager *manager, NLServerController *controller)
4CACD0 void PlayerDeathManager_update(NLDeathManager *manager)
4CB9B0 NLRespawnEntry* PlayerDeathManager_appendEntry(NLVector *queue)
52AAC0 void ServerPlayerController_readInput(NLGameServerController *controller, NLInputFrameBuffer *buffer)
52AE10 void ServerPlayerController_clearPublishedInput(NLGameServerController *controller)
52AE80 void ServerPlayerController_connectAvatarInput(NLGameServerController *controller, NLServerController *sender, NLEntity *avatar)
52AF50 void ServerPlayerController_disconnectAvatarInput(NLGameServerController *controller)
543330 unsigned int TargetSelectorComponentState_getTypeID(void)
53BA50 unsigned int AbilityReceiverComponentState_getTypeID(void)
543880 void TargetSelectorComponentState_updateAim(NLTargetSelector *selector)
54A520 void TimelineComponentState_buildTracks(NLTimelineState *timeline)
54B300 void TimelineComponent_gameSetup(NLTimelineComponent *component)
557B10 NLTimelineTrack* TimelineTrack_construct(NLTimelineTrack *track, NLTimelineState *timeline, const void *definition)
558860 NLTimelineEvent* TimelineTrack_constructEvent(NLTimelineTrack *track, unsigned char **storage, const void *definition)
577F40 void InventoryUIModel_bindPlayer(NLInventoryUIModel *model)
578020 void InventoryUIModel_refreshPlayerItems(NLInventoryUIModel *model)
579390 void InventoryUIModel_updateItemEntry(NLInventoryUIModel *model, unsigned int entryIndex, int previousIndex, void *itemData)
58B9A0 void UIHud_registerHealthModel(NLUIBinder *binder, NLHUDHealth *health)
58BB40 void UIHud_registerMode(NLUIBinder *binder, NLHudMode *mode)
58D2B0 void UIHud_bindModels(NLHudPage *hud)
58EC60 void UIHud_update(NLHudPage *hud)
58F7E0 void UIHud_updatePlayerHealth(NLHudPage *hud, bool forceUpdate)
58FAB0 void UIHud_showDeath(NLHudPage *hud, bool visible)
58FDA0 void UIHud_onReactReady(NLHudPage *hud)
592180 void* UIHud_getHealthBinding(NLView *view, NLHUDHealth *health)
592220 void* UIHud_getModeBinding(NLView *view, NLHudMode *mode)
5923F0 void UIHud_registerAbilityResource(NLUIBinder *binder, NLHUDAbilityResource *resource)
5924E0 bool HUDAbilityModel_bindCharacter(NLHudAbilityModel *model, NLView *view, unsigned int characterHandle)
5927C0 void HUDAbilityModel_update(NLHudAbilityModel *model, NLView *view, unsigned int characterHandle)
592B50 void* UIHud_getAbilityResourceBinding(NLView *view, NLHUDAbilityResource *resource)
592BF0 void UIHud_registerCrosshairModel(NLUIBinder *binder, NLHUDCrosshair *crosshair)
592D90 void HUDReticleModel_update(NLHudReticleModel *reticle, NLView *view, const NLHudWeaponModel *weapon)
592FD0 float HUDReticleModel_projectSpread(const NLHudReticleModel *reticle, float spread)
596990 void HUDHealthBars_update(void *model, NLView *view, const unsigned int *playerHandle)
59F880 void HUDMap_updatePlayerPosition(void *model, NLView *view, const unsigned int *playerHandle)
5A0440 void HUDMap_refreshLocations(void *model)
5A5E60 void HUDTimer_update(void *timer, NLView *view, unsigned int playerHandle)
5A63E0 void HUDTrials_update(NLHudTrialModel *model, NLView *view, unsigned int playerHandle, bool forceRefresh)
5A6760 void HUDTrials_markSelection(NLHudTrialModel *model, uint64_t objectNumber)
5A6840 void HUDTrials_refreshEntries(NLHudTrialModel *model)
5A8EF0 void UIHud_registerWeaponModel(NLUIBinder *binder, NLHUDWeaponData *weapon)
5A92D0 void HUDWeaponModel_update(NLHudWeaponModel *model, NLView *view, NLCharacterManager *serverCharacters, NLCharacterManager *clientCharacters)
5A9120 int HUDWeaponModel_classifyTarget(int crosshairType, NLComponent *activeWeapon, NLTargetSelector *selector, NLComponent *weaponComponent, NLCharacterManager *characters)
5A94F0 bool HUDWeaponModel_updateValues(NLHudWeaponModel *model, NLCharacterManager *serverCharacters)
5A9940 bool HUDWeaponModel_bindCharacter(NLHudWeaponModel *model, NLCharacterManager *serverCharacters, NLCharacterManager *clientCharacters)
5A9E10 void* UIHud_getWeaponBinding(NLView *view, NLHUDWeaponData *weapon)
5C6D80 void UISubtitles_update(void *subtitles, NLView *view)
A13E20 bool DialogueLine_parseTimedText(const unsigned short *text, NLVector *lines)
A14300 NLVector* DialogueLine_getTimedLines(NLDialogueLine *dialogue)
A14440 NLSubtitleLine* SubtitleLines_growAndInsert(NLVector *lines, NLSubtitleLine **insertAt)
A145D0 NLSubtitleLine* SubtitleLines_copyRange(NLSubtitleLine **first, NLSubtitleLine **last, NLSubtitleLine *destination)
412970 bool HUDInterface_isPrimaryCharacter(const NLComponent *hudInterface)
412A00 void HUDInterface_onPrimaryPlayerDeath(NLComponent *hudInterface)
0DE530 void Delegate_removeListener(NLDelegate *event, const NLCallback *listener)
191E30 void PlayerOutfitComponentState_initializeOutfits(NLOutfitState *outfit)
196620 NLOutfitEntry* OutfitList_append(NLVector *outfits, const int *id, const int *status)
1A4730 NLSessionAction* StateMachine_currentLoadWorldAction(NLStateMachine *machine)
1A4980 NLInGameState* StateMachine_getInGameState(NLStateMachine *machine, const unsigned int *stateID)
24E300 void ClientWorldUpdateLogic_onTickIntervalChanged(NLWorldUpdateLogic *logic, float tickInterval)
30C7F0 void GameSessionManager_updateFrame(NLSessionManager *manager)
30CC80 void GameSessionManager_createSession(NLSessionManager *manager, const NLSessionParameters *parameters, const NLSessionCreatedCallback *created, const NLCallback *destroyed)
30D090 void GameSessionManager_destroySession(NLSessionManager *manager)
30D110 void GameSessionManager_onLocalServerStarted(NLSessionManager *manager, bool started)
30D1B0 void GameSessionManager_onLocalServerStopped(NLSessionManager *manager, bool stopped)
30DA30 bool StartupOptions_isDeveloperMode(const void *condition)
339390 void GameClient_update(NLGameClient *client, float deltaTime)
339CD0 void GameClient_renderFrame(NLGameClient *client)
33A7E0 void GameClient_onSessionCreated(NLGameClient *client, unsigned int resultCode, NLClientSession *session)
33B000 void GameClient_onLeaveAcknowledged(NLGameClient *client)
33B050 void GameClient_onSessionDestroyed(NLGameClient *client)
33B250 void GameClient_onTransportConnected(NLGameClient *client, bool connected)
33B2D0 void GameClient_onTransportDisconnected(NLGameClient *client)
33B9D0 NLAnimationPreviewState* StateMachine_animationPreviewState(NLStateMachine *machine)
33BA70 NLLoadingJumpPointState* StateMachine_loadingJumpPointState(NLStateMachine *machine)
3A93A0 void GameUIPage_requestInputModelRefresh(NLGameUIPage *page)
3A93B0 void GameUIPage_onUnload(NLGameUIPage *page)
3A93E0 void GameUIPage_bindEvents(NLGameUIPage *page)
3A9750 void GameUIPage_update(NLGameUIPage *page)
3A98C0 void GameUIPage_publishInputMappings(NLGameUIPage *page)
3A9D40 bool GameUIPage_acceptsInput(const NLGameUIPage *page)
3A9D60 void GameUIPage_publishInputActions(NLGameUIPage *page)
3A5760 void GameSoundManager_update(NLSoundManager *sound)
3A5790 void GameSoundManager_updateListenerAndCombatAudio(NLSoundManager *sound)
3A6410 void GameSoundManager_updateGlobalParameters(NLSoundManager *sound)
424710 void JumpPointComponentState_placeTaggedPlayers(NLJumpPoint *jumpPoint)
431E10 void MultiplayerClient_createWorldBaseline(NLMultiplayerClient *client)
431EF0 bool MultiplayerClient_waitingForFrames(const NLMultiplayerClient *client)
4327B0 void MultiplayerClient_notifyConnected(NLMultiplayerClient **receiver)
432800 void MultiplayerClient_notifyConnectionFailed(NLMultiplayerClient **receiver)
432850 void MultiplayerClient_notifyDisconnected(NLMultiplayerClient **receiver)
432940 void MultiplayerClient_applyFrameAndAcknowledge(NLMultiplayerClient **receiver, unsigned int fromFrame, unsigned int toFrame, unsigned int inputFrame, NLStream *packet)
432FE0 bool MultiplayerClient_registerStreamingUnit(NLMultiplayerClient *client, const uint64_t *unitID, const NLVector *objectIDs)
434D00 void MultiplayerClientWorldUpdateLogic_prepareFrame(NLWorldUpdateLogic *logic, double elapsed)
434D90 void MultiplayerClientWorldUpdateLogic_update(NLWorldUpdateLogic *logic, float deltaTime)
46B750 void MultiplayerServer_createWorldBaseline(NLMultiplayerServer *server)
46C0F0 void MultiplayerServer_onManagerReady(NLMultiplayerServer **receiver, int slot, unsigned char managerID)
46C110 void MultiplayerServer_onManagerInitialFrameReady(NLMultiplayerServer **receiver, int slot, unsigned char managerID)
46C130 void MultiplayerServer_onFrameAck(NLMultiplayerServer **receiver, int slot, unsigned int frame)
46C950 bool MultiplayerServer_registerStreamingUnit(NLMultiplayerServer *server, const uint64_t *unitID, const NLVector *objectIDs)
46CA20 void MultiplayerServer_sendWorldUpdates(NLMultiplayerServer *server)
4B8170 void PlayerCamera_connectPrimaryCharacter(void)
4D77C0 void ProgramFlowClientStateInGame_update(NLInGameState *inGame, float deltaTime)
4D7CD0 void ProgramFlowClientStateInGame_handleAction(NLInGameState *inGame, const unsigned int *action)
4D9020 void ProgramFlowClientStateInGame_enter(NLInGameState *inGame)
4D91A0 void ProgramFlowClientStateInGame_leave(NLInGameState *inGame)
4D9540 void ProgramFlowClientStateInGame_closeGameplayMenu(NLInGameState *inGame)
4DB520 void ProgramFlowClientStateLoadingLevel_update(NLLoadingState *loading, float deltaTime)
4DB590 void ProgramFlowClientState_handleConnectionLost(NLClientState *state, const unsigned int *action)
4DB5D0 void ProgramFlowClientStateLoadingLevel_enter(NLLoadingState *loading)
4DB830 void ProgramFlowClientStateLoadingLevel_leave(NLLoadingState *loading)
4DB8D0 void ProgramFlowClientStateLoadingLevel_onLoaderFinished(NLLoadingState *loading)
4DBA00 void ProgramFlowClientStateLoadingLevel_notifyServer(NLLoadingState *loading)
4DBF40 bool StateMachine_copyLoadingParameters(NLStateMachine *machine, NLLoadingParameters *parameters)
4DC820 NLLobbyState* ProgramFlowClientStateLobby_construct(NLLobbyState *lobby)
4DC910 NLLobbyState* ProgramFlowClientStateLobby_deletingDestructor(NLLobbyState *lobby, unsigned char flags)
4DC9D0 void ProgramFlowClientStateLobby_handleAction(NLLobbyState *lobby, const unsigned int *action)
4DCB20 void ProgramFlowClientStateLobby_enter(NLLobbyState *lobby)
4DCC50 void ProgramFlowClientStateLobby_onSelectionUpdated(NLLobbyState *lobby, const NLLevelName *world, const NLLevelName *episode, unsigned char mode)
4DCCE0 void ProgramFlowClientStateLobby_onRosterUpdated(NLLobbyState *lobby, const NLVector *playerNames)
4DCD20 void ProgramFlowClientStateLobby_onPageReady(NLLobbyState *lobby)
4DCD70 void ProgramFlowClientStateLobby_leave(NLLobbyState *lobby)
4DCE10 void ProgramFlowClientStateLobby_disconnect(NLLobbyState *lobby, int reason)
4DCE60 void ProgramFlowClientStateLobby_finishLeave(NLLobbyState *lobby)
4DCE80 void ProgramFlowClientStateLobby_returnAfterConnectionLost(NLLobbyState *lobby)
4DCF10 void ProgramFlowClientStateLobby_returnAfterExit(NLLobbyState *lobby)
4DCFA0 void ProgramFlowClientStateLobby_requestStart(NLLobbyState *lobby)
4DCFF0 void ProgramFlowClientStateLobby_requestLevel(NLLobbyState *lobby, const NLLevelName *world, const NLLevelName *episode)
4DD030 void ProgramFlowClientStateLobby_requestMode(NLLobbyState *lobby, unsigned char mode)
4DD060 void ProgramFlowClientStateLobby_requestLeave(NLLobbyState *lobby)
4DD0F0 NLVector* PlayerNameVector_assign(NLVector *target, const NLVector *source)
4DE160 NLMainMenuState* ProgramFlowClientStateMainMenu_construct(NLMainMenuState *menu)
4DE250 void ProgramFlowClientStateMainMenu_onQuickStart(NLMainMenuState **receiver, const NLString *world, const NLString *episode, const NLString *jumpPoint)
4DE2F0 void ProgramFlowClientStateMainMenu_update(NLMainMenuState *menu, float deltaTime)
4DE3E0 void ProgramFlowClientStateMainMenu_handleAction(NLMainMenuState *menu, const unsigned int *action)
4DE580 void ProgramFlowClientStateMainMenu_enter(NLMainMenuState *menu)
4DE790 void ProgramFlowClientStateMainMenu_leave(NLMainMenuState *menu)
4DEAA0 void ProgramFlowClientStateMainMenu_startLevel(NLMainMenuState *menu, const NLString *world, const NLString *episode, const NLString *jumpPoint, bool loadJumpPointLayer)
4DEC10 void ProgramFlowClientStateMainMenu_continueGame(NLMainMenuState *menu)
4DECB0 void ProgramFlowClientStateMainMenu_hostLan(NLMainMenuState *menu)
4DED40 void ProgramFlowClientStateMainMenu_joinLan(NLMainMenuState *menu, const NLNetworkAddress *hostAddress)
4DEDB0 void ProgramFlowClientStateMainMenu_submitSession(NLMainMenuState *menu, const NLSessionParameters *parameters)
4DEF30 void ProgramFlowClientStateMainMenu_requestExit(NLMainMenuState *menu)
4DEF40 void ProgramFlowClientStateMainMenu_onSessionCreated(NLMainMenuState *menu, unsigned int resultCode)
4DFDD0 bool StateMachine_copyMainMenuParameters(NLStateMachine *machine, NLMenuParameters *parameters)
4E1D70 void ProgramFlowClientStatePauseMultiplayer_update(NLPauseState *pause, float deltaTime)
4E1DC0 void ProgramFlowClientStatePauseMultiplayer_enter(NLPauseState *pause)
4E1E90 void ProgramFlowClientStatePauseMultiplayer_leave(NLPauseState *pause)
4E1F10 void ProgramFlowClientStatePauseMultiplayer_resume(NLPauseState *pause)
4E1F30 void ProgramFlowClientStatePauseMultiplayer_quitToMenu(NLPauseState *pause)
4E2E30 void ProgramFlow_initializePlatformProfile(void *state)
4E48C0 void ProgramFlowClientStateSplashScreen_update(NLSplashState *splash, float deltaTime)
4E4DD0 void ProgramFlowClientStateSplashScreen_enter(NLSplashState *splash)
4E5000 void ProgramFlowClientStateSplashScreen_leave(NLSplashState *splash)
4EAE10 void ProgramFlowServerStateLoadingLevel_update(NLServerLoadingState *loading, float deltaTime)
4EAE50 void ProgramFlowServerStateLoadingLevel_handleAction(NLServerLoadingState *loading, const unsigned int *action)
4EAF90 void ProgramFlowServerStateLoadingLevel_enter(NLServerLoadingState *loading)
4EB1F0 void ProgramFlowServerStateLoadingLevel_onLoaderFinished(NLServerLoadingState *loading)
4EBB40 void ProgramFlowServerStateLobby_handleAction(NLServerState *lobby, const unsigned int *action)
4EBC10 void ProgramFlowServerStateLobby_enter(NLServerLobbyState *lobby)
4ED7D0 void ProgramFlowServerStatePreGameWait_enter(NLServerState *state)
508A20 bool GameRender_beginFrame(NLRenderState *render, bool updateVisibility)
58E900 bool UIHud_acceptsGameplayMenuInput(const NLHudPage *hud)
5ACF40 void UILobbyMenu_onSelectedLevelChanged(NLLobbyPage *page, const NLLevelName *world, const NLLevelName *episode)
5ACFC0 void UILobbyMenu_onSelectedGameModeChanged(NLLobbyPage *page, unsigned char mode)
5AD030 void UILobbyMenu_onStartGamePressed(NLLobbyPage *page)
5AD090 void UILobbyMenu_onExitLobbyPressed(NLLobbyPage *page)
5AD0F0 void UILobbyMenu_publishSelection(NLLobbyPage *page, const NLLevelName *world, const NLLevelName *episode, unsigned char mode)
5AD1A0 void UILobbyMenu_publishRoster(NLLobbyPage *page, const NLVector *playerNames)
5AD5C0 void UILobbyMenu_bindEvents(NLLobbyPage *page)
5AD8D0 void UILobbyMenu_onFinishLoad(NLLobbyPage *page)
5AE0D0 NLMainMenuPage* UIMainMenu_construct(NLMainMenuPage *page)
5AEA30 void UIMainMenu_onUnload(NLMainMenuPage *page)
5AEAB0 void UIMainMenu_bindEvents(NLMainMenuPage *page)
5AF3B0 void UIMainMenu_onFinishLoad(NLMainMenuPage *page)
5AFA10 void UIMainMenu_update(NLMainMenuPage *page)
5AFA40 void UIMainMenu_onNewGame(NLMainMenuPage *page)
5AFA90 void UIMainMenu_onContinueGame(NLMainMenuPage *page)
5AFB50 void UIMainMenu_onResumeClicked(NLMainMenuPage *page)
5AFBB0 void UIMainMenu_onRestartCheckpoint(NLMainMenuPage *page)
5AFC10 void UIMainMenu_onRestartLevel(NLMainMenuPage *page)
5AFC70 void UIMainMenu_onQuit(NLMainMenuPage *page)
5AFCD0 void UIMainMenu_onQuitToSplash(NLMainMenuPage *page)
5AFD30 void UIMainMenu_onExit(NLMainMenuPage *page)
5AFD50 void UIMainMenu_onLevelSelected(NLMainMenuPage *page, const NLString64 *world, const NLString64 *episode, const NLString64 *jumpPoint)
5AFDE0 void UIMainMenu_onMissionSelected(NLMainMenuPage *page, unsigned int saveSlot)
5AFF70 void UIMainMenu_onCreateServer(NLMainMenuPage *page)
5AFFD0 void UIMainMenu_onJoinServer(NLMainMenuPage *page, const NLString64 *address)
5B0080 void UIMainMenu_onConnectToServer(NLMainMenuPage *page, const NLString64 *address)
5B0140 void UIMainMenu_saveOptions(NLMainMenuPage *page)
5B0540 NLProfileBinding* GameUI_bindProfileInformation(NLProfileBinding *result@<rcx>, void *view@<rdx>, NLString64 *profileName@<r9>)
5B0CA0 void UIMainMenu_publishShowMenu(void *view@<rcx>, const NLMenuOptions *options@<r8>)
5EF510 void WorldLoader_loadEpisode(NLWorldLoader *loader, const char *world, const char *episode, const char *jumpPoint, bool loadJumpPointLayer, const NLCallback *completion)
2EBFF0 void* EpisodeManager_findEpisode(NLEpisodeManager *manager, const char *name)
2EC6C0 void EpisodeManager_unloadCurrentEpisode(NLEpisodeManager *manager, bool loadJumpPointLayer)
375F40 void ObjectBatchManager_update(void *manager)
500E40 void LayerManager_registerLayer(NLLayerManager *manager, const NLPath *path, const uint64_t *layerRef, bool global, bool startImmediately)
5013A0 void LayerManager_removeLayersByPath(NLLayerManager *manager, const NLVector *paths)
531AF0 void StaticObject_loadResources(void *object)
537630 NLStreamingPositions* StreamingManager_construct(NLStreamingPositions *manager, NLWorld *world)
5379A0 void StreamingManager_handleMessage(NLStreamingPositions *manager, const char **message)
537DE0 void StreamingManager_updatePositions(NLStreamingPositions *manager)
5EF670 void WorldLoader_loadEpisodeByID(NLWorldLoader *loader, uint64_t episodeID, const NLString *jumpPoint, void *unused, bool immediate, bool loadJumpPointLayer, const NLCallback *completion)
5EF8C0 void WorldLoader_reloadEpisode(NLWorldLoader *loader, uint64_t episodeID, const NLString *jumpPoint, bool loadJumpPointLayer, const NLCallback *completion)
88A640 int LeaderboardContent_read(void *content, NLContentReader *reader, bool inherited)
88C670 int SurvivalContent_read(NLSurvivalContent *content, NLContentReader *reader, bool inherited)
88D2A0 int DeathmatchContent_read(NLModeContent *content, NLContentReader *reader, bool inherited)
5F03C0 bool WorldLoader_layerContainsJumpPoint(const NLString *worldDirectory, const NLString *layerName, const NLString *jumpPoint)
""",
    CORE: """
020680 NLAnimationMixer* getAnimationMixer(NLAnimationSystemComponent *animation)
021DD0 void onServerUpdateChanged(NLAnimationSystemState *state)
022320 void instantiateAnimationSystem(NLAnimationSystemComponent *animation)
022780 void updateAnimationSystem(NLAnimationSystemComponent *animation)
03B130 NLSessionParameters* assignSessionParameters(NLSessionParameters *target, const NLSessionParameters *source)
03FBC0 void requestStartLoadingGame(NLServerSessionRPC *serverRPC)
0405A0 void requestChangeSelectedLobbyLevel(NLServerSessionRPC *serverRPC, const NLLevelName *world, const NLLevelName *episode)
0408C0 void requestChangeSelectedGameMode(NLServerSessionRPC *serverRPC, const unsigned char *mode)
040A80 NLClientController* getPlayerController(NLClientSession *session)
040A90 bool isAvatarSelectionFinished(const NLClientSession *session)
085DF0 int getGameMode(const void *gameModeComponent)
080D60 void modePlayerJoined(NLModeState *state, NLServerController *controller)
080D30 NLDeathmatchRules* instantiateDeathmatch(NLModeState *state)
080F40 NLDeathmatchRules* Deathmatch_construct(NLDeathmatchRules *rules, NLModeState *state)
0814A0 void Deathmatch_update(NLDeathmatchRules *rules)
0814D0 void Deathmatch_spawnAvatar(NLDeathmatchRules *rules, NLServerController *controller)
081AA0 void Deathmatch_onPlayerDied(NLDeathmatchRules *rules, NLEntity *victim, NLEntity *killer, NLServerController *controller)
08A560 NLSurvivalRules* instantiateSurvival(NLModeState *state)
08A770 void Survival_update(NLSurvivalRules *rules)
08A7D0 void Survival_onPlayerJoined(NLSurvivalRules *rules, NLServerController *controller)
08A7F0 void Survival_onPlayerLeft(NLSurvivalRules *rules, NLServerController *controller)
08A800 void Survival_onPlayerDied(NLSurvivalRules *rules, NLEntity *victim, NLEntity *killer, NLServerController *controller)
08A810 void Survival_spawnAvatar(NLSurvivalRules *rules, NLServerController *controller)
08FB60 void leaderboardSetName(NLLeaderboardState *state, int slot, const NLString64 *name)
08FB80 void leaderboardAddKill(NLLeaderboardState *state, int slot)
08FB90 void leaderboardAddDeath(NLLeaderboardState *state, int slot)
08FBC0 NLLeaderboard* constructLeaderboard(NLLeaderboard *board, NLLeaderboardState *state)
08FF30 void setupLeaderboard(NLLeaderboard *board)
08FF60 void updateLeaderboard(NLLeaderboard *board)
08FFF0 void leaderboardPlayerDied(NLLeaderboard *board, NLEntity *victim, NLEntity *killer, NLServerController *controller)
0900F0 void leaderboardClientConnected(NLLeaderboard *board, int slot)
090140 void leaderboardAvatarSet(NLLeaderboard *board, int slot, NLEntity *avatar)
090270 void leaderboardSetPlayerName(NLLeaderboard *board, int slot, const NLString64 *name)
0FF2B0 void startClientLoadingEpisode(NLClientSession *session, const NLString64 *episode, const NLString64 *jumpPoint, bool fromSave)
19DD00 void startServerLoadingEpisode(NLServerSession *session, const NLString64 *episode, const NLString64 *jumpPoint, bool fromSave)
19E9D0 void broadcastSelectedMode(NLServerSession *session, unsigned char mode)
0A9380 NLGameWindow* getGameWindow(void)
0A9500 void processEvents(NLGameWindow *window)
0A97B0 void* getHWND(const NLGameWindow *window)
0DB5A0 NLLoadingParameters* constructLoadingParameters(NLLoadingParameters *result, int mode, const NLString *world, const NLString *episode, const NLString *jumpPoint, bool loadJumpPointLayer, int saveSlot)
0DB7A0 void destroyLoadingParameters(NLLoadingParameters *parameters)
0FEFE0 void leaveClientSession(NLClientSession *session, const NLCallback *leaveComplete)
0FF0C0 NLServerSessionRPC* serverRPC(NLClientSession *session)
0FFD90 int getClientIndex(const NLClientSession *session)
0FFEE0 void onDisconnectedFromServer(NLClientSession *session)
1109E0 NLEntity* getAvatarObject(NLClientController *controller)
110AA0 void avatarObjectSet(NLClientController *controller, const uint64_t *avatarID, bool singlePlayer)
110B40 void ClientPlayerController_applyAvatarAssignment(const NLAvatarAssignment *assignment, const uint64_t *avatarID)
110CC0 void avatarObjectCleared(NLClientController *controller)
110E20 void ClientPlayerController_invokeAvatarAssignment(const NLDeferredAvatarCallback *callback, const uint64_t *avatarID)
126CE0 void hide(NLEntity *entity, bool hidden, unsigned int reasons, bool deferred)
135490 void executeClientTransition(NLGameClient *client, const unsigned int *transition, int executionType)
1354D0 void sendActionThreadSafe(NLGameClient *client, const unsigned int *action)
1355E0 const NLClientSession* getGameSession(const NLGameClient *client)
1355F0 void* getClientTransport(NLGameClient *client)
135E80 bool isRunning(const NLGameServer *server)
135EA0 void sendAction(NLGameServer *server, const unsigned int *action, void *parameters)
135ED0 NLServerSession* getServerSession(NLGameServer *server)
14CB00 void startLocalServer(NLLocalServerRunner *runner, const NLSessionParameters *parameters, const NLBoolCallback *started, const NLBoolCallback *stopped)
14D250 const char* getCreationResultString(unsigned int resultCode)
14D2A0 NLSessionParameters* constructSessionParameters(NLSessionParameters *parameters)
14D3A0 void destroySessionParameters(NLSessionParameters *parameters)
14D3F0 NLSessionParameters* startSinglePlayerLevel(NLSessionParameters *result, const NLString *world, const NLString *episode, const NLString *jumpPoint, bool loadJumpPointLayer, bool startNewGame, float tickRate)
14D4D0 NLSessionParameters* startLocalMultiplayerLevel(NLSessionParameters *result, const NLString *world, const NLString *episode, const NLString *jumpPoint, bool loadJumpPointLayer, float tickRate)
14D5A0 NLSessionParameters* loadSinglePlayerGame(NLSessionParameters *result, const char *world, const char *episode, const char *jumpPoint, float tickRate)
14D670 NLSessionParameters* hostLanMultiplayerGame(NLSessionParameters *result, const char *sessionName, const char *world, const char *episode, float tickRate)
14D7F0 NLSessionParameters* joinLanMultiplayerGame(NLSessionParameters *result, const NLNetworkAddress *hostAddress)
19EB50 NLServerController* getServerPlayerController(NLServerSession *session, int slot)
19EB90 int getPlayerCount(const NLServerSession *session)
19ECD0 void trySelectAvatarForAllPlayers(NLServerSession *session)
1A49D0 void setAvatarObject(NLServerController *controller, const unsigned int *instanceHandle)
1BF690 void teleport(NLTransformComponent *component, const NLTransform *previous, const NLTransform *next)
031B10 NLCollisionPackage* getCollisionPackage(NLDynamicCollision *collision)
076700 NLDynamicSpawner* getDynamicEntitySpawner(int networkRole)
077540 void networkSpawn(NLDynamicSpawner *spawner, const uint64_t *entityID, const uint64_t *archetypeID)
0775F0 void networkDespawn(NLDynamicSpawner *spawner, const uint64_t *entityID)
0DC060 int getSystemGroup(NLEntity *entity)
0DCC80 NLVec4* getBulletRayHitPositionWithResult(NLVec4 *result, const NLVec4 *origin, const NLVec4 *direction, bool alternateLayer, float range, float width, NLPhysicsScene *scene, int group, NLPhysicsQueryHit *hit, void *ignoreCallback)
0EC3C0 void switchInputToWrite(NLInputFrameBuffer *buffer)
0EC3F0 void switchInputToRead(NLInputFrameBuffer *buffer)
0EC420 void serializeInput(NLInputFrameBuffer *buffer, NLStream *output)
11E400 void syncTransformUpdate(NLDynamicCollision *collision)
11E4D0 void syncPreviousTransformUpdate(NLDynamicCollision *collision)
11E5A0 void syncTransformComponent(NLDynamicCollision *collision)
11E790 void activateVariableUpdate(NLDynamicCollision *collision)
11E870 void syncUpdate(NLDynamicCollision *collision)
11FF40 void updateRenderOutputPins(NLDynamicCollision *collision)
1337F0 NLPhysicsScene* getPhysicsScene(const NLComponent *component)
13CE90 bool isEquipped(const NLItemState *item)
142E10 void connectItemParentPins(NLItemBoneAttachment *attachment)
143380 void onParentChange(NLItemBoneAttachment *attachment)
143260 void teleportToParent(NLItemBoneAttachment *attachment)
143570 void setupItemBoneUpdates(NLItemBoneUpdater *updater)
1435E0 void activateItemBoneUpdates(NLItemBoneUpdater *updater)
1436A0 void updateItemParentPins(NLItemBoneUpdater *updater)
143720 void updateItemRenderTransform(NLItemBoneUpdater *updater)
143920 void updateItemAttachments(NLItemBoneUpdater *updater)
143D60 void updateItemBoneMapping(NLItemBoneUpdater *updater)
143E80 void updateItemBoneStorage(NLItemBoneUpdater *updater)
1441E0 void updateItemBonePositions(NLItemBoneUpdater *updater, float interpolation)
146660 void onEquip(NLItemState *item)
1466C0 void setHolder(NLItemState *item, unsigned int holderHandle)
14EDB0 void fireTransformChanged(NLMeshState *mesh)
14F960 void variableUpdate(NLMeshComponent *mesh)
14FA90 void interpolateTransform(NLMeshComponent *mesh)
1505A0 void teleportMesh(NLMeshComponent *mesh, const NLTransform *pose)
1505D0 void transformUpdated(NLMeshComponent *mesh)
19E240 void clearAvatarObject(NLServerSession *session, NLEntity *avatar)
1BFA30 void setWorldTransform(NLTransformComponent *component, const NLTransform *pose)
1BFC70 void setPreviousWorldTransform(NLTransformComponent *component, const NLTransform *pose)
""",
    UI: """
0028F0 bool isPageLoaded(NLPage *page)
0029E0 void* getView(NLPage *page)
002A00 bool isReadyForBindings(const NLPage *page)
002A30 void triggerEvent(NLPage *page, const char *name)
002D00 void PageViewListener_onFinishLoad(NLViewRecord *record, const char *url, bool mainFrame)
002D20 void PageViewListener_onReadyForBindings(NLViewRecord *record)
0035E0 unsigned int addPage(NLUISystem *system, NLPage *page, int width, int height)
003F30 void updateSystem(NLUISystem *system)
004190 void loadUrl(NLUISystem *system, unsigned int viewIndex, const char *url)
004330 void* getNativeView(NLUISystem *system, unsigned int viewIndex)
0086B0 NLPage* constructPage(NLPage *page, const char *resourcePath, bool interactive, int renderPriority)
008950 void loadPage(NLPage *page)
0089B0 void unloadPage(NLPage *page)
008B60 void onReadyForBindings(NLPage *page)
008CF0 void onFinishLoad(NLPage *page)
009240 void bindEvent(NLPage *page, int bindingKind, const NLString64 *eventName, NLEventHandler *handler)
009870 bool areResourcesReady(NLPage *page, unsigned int group)
02AFC0 void BlobResourceHandler_onResourceRequest(NLResourceHandler *handler, NLUIGTRequest *request, NLUIGTResponse *response)
02B750 NLPageResource* BlobResourceHandler_acquirePageResource(NLResourceHandler *handler, uint64_t resourceID, void *listener)
02B9C0 void BlobResourceHandler_releaseResponse(const NLResponseCleanup *cleanup)
""",
    NET: """
00C3A0 void destroyAddress(NLNetworkAddress *address)
012220 const char* getAddress(const NLNetworkAddress *address)
0122D0 NLNetworkAddress* assignAddress(NLNetworkAddress *address, const NLNetworkAddress *source)
012610 NLNetworkAddress* constructEmptyAddress(NLNetworkAddress *result)
012680 NLNetworkAddress* constructAddress(NLNetworkAddress *result, const char *addressAndPort)
012700 NLNetworkAddress* constructAddressFromIP(NLNetworkAddress *result, const char *host, unsigned short port)
012760 void setAddress(NLNetworkAddress *address, const char *addressAndPort)
012C90 void setHostAndPort(NLNetworkAddress *address, const char *host, unsigned short port)
013150 bool resolveAddress(NLNetworkAddress *address)
013260 bool tryResolveAddress(const char *text, NLNetworkAddress *address)
013360 NLNetworkAddress* createFromHostname(NLNetworkAddress *result, unsigned short port)
01CD70 void setManagerBit(NLManagerMask *mask, unsigned char managerID)
01CE60 const uint64_t* getStreamingUnit(const NLStreamingManager *manager)
01CE70 unsigned int getObjectCount(const NLStreamingManager *manager)
01E560 bool registerStreamingUnit(NLWorldFacade *facade, const uint64_t *unitID, const NLVector *objectIDs)
01E7D0 bool bindStreamingUnit(NLWorldFacade *facade, const uint64_t *unitID, unsigned int managerID)
01EE00 void createWorldStateBaseline(NLWorldFacade *facade, int networkRole)
01CD40 void* getDynamicNetworkStateManager(NLWorldFacade *facade)
01EEE0 void deleteWorldState(NLWorldFacade *facade)
020E60 void clearWorldStates(NLWorldFacade *facade, int role)
02CB80 void clearDynamicState(void *manager, int role)
01F020 void createCombinedDeltaPacket(NLWorldFacade *facade, unsigned int fromFrame, unsigned int toFrame, NLStream *output, int role, const NLManagerMask *enabled, const NLManagerMask *initial)
01F510 bool applyCombinedDeltaPacket(NLWorldFacade *facade, unsigned int fromFrame, unsigned int toFrame, unsigned int inputFrame, NLStream *input, int role)
0205E0 bool hasFrame(const NLWorldFacade *facade, unsigned int frame)
020100 void loadInterpolatedState(NLWorldFacade *facade, unsigned int fromFrame, float fraction, unsigned int toFrame, int role, const NLLoadFilter *filter)
0203E0 bool loadStateForPredictedObjects(NLWorldFacade *facade, unsigned int frame, int role)
025B80 void applyLoadFilter(const NLStreamingManager *manager, void *changedObjects, const NLLoadFilter *filter)
03FC50 void loadStreamingState(NLStreamingManager *manager, unsigned int frame, const NLLoadFilter *filter, int role)
03FCD0 void loadInterpolatedStreamingState(NLStreamingManager *manager, unsigned int fromFrame, float fraction, unsigned int toFrame, const NLLoadFilter *filter, int role)
021320 void updatePredictionForObject(NLWorldFacade *facade, const uint64_t *entityID, bool predicted)
044B70 void sendManagerReady(NLNetworkClient *client, unsigned char managerID)
044BE0 void sendManagerInitialFrameReady(NLNetworkClient *client, unsigned char managerID)
044C50 void sendFrameAck(NLNetworkClient *client, unsigned int frame)
046750 bool sendFrameDelta(NLNetworkServer *server, int slot, unsigned int fromFrame, unsigned int toFrame, unsigned int inputFrame, const NLStream *packet)
046780 bool sendReliableFrameDelta(NLNetworkServer *server, int slot, unsigned int fromFrame, unsigned int toFrame, unsigned int inputFrame, const NLStream *packet)
047200 bool sendFrameDeltaInternal(NLNetworkServer *server, int channel, int slot, unsigned int fromFrame, unsigned int toFrame, unsigned int inputFrame, const NLStream *packet)
""",
    RL: """
01BED0 void destroyString(NLString *string)
061180 uint16_t getClassID(const uint64_t *globalID)
08ED00 NLNamedMutex* constructProfileMutex(NLNamedMutex *result, const NLLevelName *name, bool initiallyOwned)
08ED70 NLNamedMutex* constructNamedMutex(NLNamedMutex *result, const char *name, bool initiallyOwned)
09F210 void executeTransition(NLStateMachineState *state, const unsigned int *transition, int executionType, void *parameters)
0C9C00 unsigned char getNetworkUpdateState(const NLUpdateObjectState *state)
0C9C20 void setComponentPrediction(NLUpdateObjectState *state, bool enabled)
134150 NLGlobalIDMap* getGlobalIDMap(void)
135180 bool hasLocalAuthority(const NLComponentBase *component)
13B6B0 bool isResourceBatchReady(const NLResourceBatch *batch)
1515A0 NLStateStorage* getStateStorage(NLStateMachine *machine, const unsigned int *stateID)
16F440 void clearString(NLString *string)
197AC0 NLBufferedMemoryFile* constructBufferedMemoryFile(NLBufferedMemoryFile *result, const char *data, size_t byteCount)
197E70 size_t getSize(const NLBufferedMemoryFile *file)
197EE0 void readBytes(NLBufferedMemoryFile *file, void *destination, size_t byteCount)
1980A0 void seek(NLBufferedMemoryFile *file, int64_t offset, int seekMode)
19BF80 NLFileArchive* constructFileArchive(NLFileArchive *archive, NLBaseFile *file, int endianness)
1CFF90 bool isHidden(const NLEntity *entity, unsigned int reasons)
1CFFA0 void hide(NLEntity *entity, bool hidden, unsigned int reasons, bool deferred)
1D0FB0 void setClientSidePrediction(NLEntity *entity, bool enabled)
1D6710 void* findGlobalID(const NLGlobalIDMap *map, const uint64_t *globalID)
1DBE50 void* allocateMemory(size_t byteCount, size_t alignment)
02F1D0 NLDeathPin* getPinMetadata(NLFlowType *type, unsigned int index)
02F200 int findPinIndex(NLFlowType *type, const char *name)
02F480 NLFlowType* getFlowNodeTypeInfo(unsigned int index)
1341F0 NLEntity* getGameObjectStateForInstanceID(void *manager, unsigned int instanceID)
1D0BA0 NLComponent* getComponentByTypeId(NLEntity *entity, unsigned int typeID)
""",
    PHYS: """
003650 void setSize(NLControllerShape *shape, float height, float radius, float maxStepHeight)
003690 NLTransform* getTransform(const NLControllerShape *shape, NLTransform *result)
0036B0 float getHeight(const NLControllerShape *shape)
0036C0 float getRadius(const NLControllerShape *shape)
0036D0 float getMaxStepHeight(const NLControllerShape *shape)
0036E0 bool isPlayer(const NLControllerShape *shape)
0036F0 bool isUsingGravity(const NLControllerShape *shape)
003950 NLTransform* getPreviousTransform(const NLPhysicsController *controller, NLTransform *result)
003970 NLVec4* getVelocity(const NLPhysicsController *controller, NLVec4 *result)
003980 NLVec4* getGroundVelocity(const NLPhysicsController *controller, NLVec4 *result)
0039B0 unsigned int getShapesHit(const NLPhysicsController *controller)
005D80 NLPhysicsController* constructCharacterController(NLPhysicsController *controller, NLControllerShape *shape, void *owner, int group)
005F10 void addToWorld(NLPhysicsController *controller)
006130 NLPxController* createController(NLPhysicsController *controller, NLPhysXScene *scene)
007B00 NLVec4* getCapsulePosition(const NLPhysicsController *controller, NLVec4 *footPosition)
004A80 size_t getBodyCount(const NLCollisionPackage *package)
004AE0 NLTransform* getCurrentWorldFromBodyTransform(const NLCollisionPackage *package, NLTransform *result, int bodyIndex)
086510 void recordBodyMoved(NLCollisionPackage *package, int bodyIndex)
086920 void callSyncRecordedState(NLCollisionPackage *package)
086940 void snapBufferedTransform(NLCollisionPackage *package, int bodyIndex, bool skipNotification)
086A90 NLTransform* getWorldFromLocalTransform(const NLCollisionPackage *package, NLTransform *result, float interpolation)
008590 int getPhysicsLayer(const NLPhysicsController *controller)
052150 bool PhysicsScene_sweepClosest(NLPhysicsScene *scene, const NLPxGeometry *shape, const NLVec3 *fromCenter, const float *rotationWXYZ, const NLVec3 *toCenter, const NLPhysicsQueryFilter *filter, NLPhysicsQueryHit *hit, bool findPenetration, bool anyHit)
0545E0 bool castCapsuleRay(NLPhysicsScene *scene, float radius, float height, const NLVec3 *fromFoot, const NLVec3 *toFoot, int layer, int group)
054660 bool castCapsuleRayWithHit(NLPhysicsScene *scene, float radius, float height, const NLVec3 *fromFoot, const NLVec3 *toFoot, int layer, int group, NLPhysicsQueryHit *hit)
0546C0 bool castFilteredCapsuleRay(NLPhysicsScene *scene, float radius, float height, const NLVec3 *fromFoot, const NLVec3 *toFoot, const NLPhysicsQueryFilter *filter, NLPhysicsQueryHit *hit)
088640 void setWorldFromPivot(NLCollisionPackage *package, int bodyIndex, const NLTransform *pose)
088770 NLTransform* getWorldFromPivot(const NLCollisionPackage *package, NLTransform *output, int bodyIndex)
""",
    AI: """
09B530 void waitForAIJobs(NLBonsaiManager *manager)
09B570 void updatePrePhysics(NLBonsaiManager *manager)
09B740 void updateEndOfFrame(NLBonsaiManager *manager, float deltaTime)
""",
}

# Keep the imports typed too: otherwise Hex-Rays can drop the forwarded
# address in joinLan and reconstruct the loading calls with missing arguments.
EXE_IMPORTS = {
    0xCDBAC8: (CORE, 0xDB5A0), 0xCDBBD8: (CORE, 0x19ECD0), 0xCDB078: (CORE, 0x135EA0),
    0xCDB250: (CORE, 0x1354D0), 0xCDC400: (CORE, 0x1BF690), 0xCDCAC0: (NET, 0x1EE00),
    0xCDCAF0: (NET, 0x44B70), 0xCDCBD8: (NET, 0x1CD70), 0xCDF288: (RL, 0x19BF80),
    0xCDF588: (RL, 0x8ED00), 0xCDAC08: (AI, 0x9B740), 0xCDAC10: (AI, 0x9B530),
    0xCE1168: (UI, 0x8950), 0xCE11D8: (UI, 0x9240),
    0xCDBB08: (CORE, 0x14D670), 0xCDBB30: (CORE, 0x14D7F0), 0xCDBB38: (CORE, 0x14D250),
    0xCDBB18: (CORE, 0x14D3F0), 0xCDBB20: (CORE, 0x14D4D0), 0xCDBB28: (CORE, 0x14D5A0),
    0xCDB260: (CORE, 0x14D3A0), 0xCDBA90: (CORE, 0xDB7A0),
    0xCDC138: (CORE, 0x1355F0), 0xCDC108: (CORE, 0x135ED0), 0xCDC078: (CORE, 0xFF0C0),
    0xCDBAF0: (CORE, 0x408C0), 0xCDBAF8: (CORE, 0x405A0), 0xCDBB00: (CORE, 0x3FBC0),
    0xCDC9E8: (NET, 0x12680), 0xCDC9F0: (NET, 0xC3A0), 0xCDC9F8: (NET, 0x122D0),
    0xCDCA00: (NET, 0x12610), 0xCDCA18: (NET, 0x13150), 0xCDCBC0: (NET, 0x13260),
    0xCDCBD0: (NET, 0x13360), 0xCDCB58: (NET, 0x1E560), 0xCDCC28: (NET, 0x1F020),
    0xCDCB00: (NET, 0x1F510), 0xCDCB20: (NET, 0x44BE0), 0xCDECA8: (RL, 0x9F210),
    0xCE1170: (UI, 0x89B0), 0xCE11B8: (UI, 0x4330),
    0xCDB400: (CORE, 0xFEFE0), 0xCDE420: (RL, 0x16F440),
    0xCDABF0: (AI, 0x9B570), 0xCDB080: (CORE, 0x19EB50), 0xCDB258: (CORE, 0x14D2A0),
    0xCDB270: (CORE, 0x14CB00), 0xCDB2D8: (CORE, 0x3B130), 0xCDB320: (CORE, 0x1109E0),
    0xCDB588: (CORE, 0x135E80), 0xCDBA58: (CORE, 0x1A49D0), 0xCDBB60: (CORE, 0x135490),
    0xCDBBF8: (CORE, 0xA97B0), 0xCDC120: (CORE, 0xA9380), 0xCDB210: (CORE, 0xA9500), 0xCDC190: (CORE, 0x85DF0),
    0xCDCAF8: (NET, 0x205E0), 0xCDCB08: (NET, 0x44C50), 0xCDCB18: (NET, 0x1E7D0),
    0xCDCB80: (NET, 0x20100), 0xCDCB90: (NET, 0x203E0),
    0xCDCC18: (NET, 0x46750), 0xCDCC20: (NET, 0x46780), 0xCDFA20: (RL, 0x1D0FB0),
    0xCE0328: (RL, 0x1BED0), 0xCE0340: (RL, 0x1D6710), 0xCE0720: (RL, 0x1DBE50),
    0xCE11C8: (UI, 0x86B0), 0xCE11A0: (UI, 0x3F30), 0xCDEDE8: (RL, 0x1515A0),
    0xCDCAE8: (NET, 0x21320),
    0xCDBA50: (CORE, 0x19E240), 0xCDC428: (CORE, 0x1337F0), 0xCDC430: (CORE, 0xDC060),
    0xCDB510: (CORE, 0xDCC80),
    0xCE0C80: (RL, 0x1D0BA0), 0xCE0CA0: (RL, 0x1341F0), 0xCE0350: (RL, 0x2F480),
    0xCDF7A8: (RL, 0x2F200), 0xCDE478: (RL, 0x2F1D0), 0xCDCF68: (PHYS, 0x88770),
}
IMPORTS = {
    EXE: EXE_IMPORTS,
    CORE: {0x58C610: (NET, 0x12610), 0x58C690: (NET, 0x122D0), 0x58C698: (NET, 0xC3A0),
           0x58DB68: (RL, 0x1D6710), 0x58E0E8: (RL, 0x16F440), 0x58E420: (RL, 0x1D0FB0),
           0x58ED78: (RL, 0x1DBE50), 0x58EE80: (RL, 0x1BED0)},
    UI: {0xF2B30: (RL, 0x1DBE50), 0xF2B58: (RL, 0x1BED0), 0xF2B90: (RL, 0x13B6B0)},
    NET: {0x97710: (RL, 0x1BED0), 0x97850: (RL, 0x1D6710), 0x978B8: (RL, 0x1DBE50)},
    AI: {0x4339D0: (RL, 0x1BED0), 0x433CE8: (RL, 0x1D6710), 0x434858: (RL, 0x1DBE50)},
}
# The binary folds const and non-const getGameSession into the same body.
# The lobby update also shares its empty body with unrelated virtual methods.
EXE_SLOTS = {
    0xCDC080: "NLClientSession* (__fastcall *slot)(NLGameClient *client)",
    0xCDC738: "bool (__fastcall *slot)(void *input, int action, bool repeated)",
    0xCDC850: "bool (__fastcall *slot)(const void *input)",
    0xD75868: "void (__fastcall *slot)(NLLobbyState *lobby, float deltaTime)",
    0xD763F0: "void (__fastcall *slot)(NLPauseState *pause, const unsigned int *action)",
    0xCE0330: "void (__fastcall *slot)(void *allocation)",
    0xCDECE0: "int64_t (__fastcall *slot)(void)",
    0xCDECD0: "void (__fastcall *slot)(void)",
    0xCDDD48: "void* (__fastcall *slot)(void)",
    0xCDD650: "void (__fastcall *slot)(void *factory, unsigned char locations)",
    0xCE0808: "bool (__fastcall *slot)(const unsigned int *leftID, const unsigned int *rightID)",
    0xCDF550: "void (__fastcall *slot)(void)", 0xCDF558: "void (__fastcall *slot)(void)",
    0xD6CB70: "const NLWorldStepStatus* (__fastcall *slot)(const NLWorldUpdateLogic *logic)",
    0xD5C970: "void (__fastcall *slot)(NLEntity *entity, bool enabled)",
    0xD7F118: "void (__fastcall *slot)(NLGameServerController *controller, NLInputFrameBuffer *buffer)",
    0xD83600: "void (__fastcall *slot)(NLTimelineComponent *component)",
    0xD890C0: "void (__fastcall *slot)(NLHudPage *hud)", 0xD890C8: "void (__fastcall *slot)(NLHudPage *hud)",
}
PHYS_SLOTS = {
    0x131138: "bool (__fastcall *slot)(const NLVec3 *direction, float distance, const NLPxGeometry *moving, const NLPxPose *start, const NLPxGeometry *obstacle, const NLPxPose *pose, NLPxSweepHit *hit, const unsigned short *flags, float inflation)",
}
# The structure offset on the instruction tells Hex-Rays which virtual
# prototype supplies the arguments, including deltaTime and elapsed in XMM1.
CALL_OPERANDS = {
    EXE: {
        0x30C9EB: ("NLGameClientMethods", "update"),
        0x4D7801: ("NLWorldUpdateMethods", "update"),
        0x4D8030: ("NLWorldUpdateMethods", "prepare"),
    },
    CORE: {0x110C09: ("NLEntityMethods", "setClientSidePrediction")},
}
GLOBALS = {
    EXE: {
        0x1166E20: ("g_startupOptions", "NLStartupOptions *"),
        0x1166ED0: ("g_sessionManager", "NLSessionManager *"),
        0x1166FD0: ("g_renderState", "NLRenderState *"),
        0x1182740: ("g_activeSessionParameters", "NLSessionParameters"),
        0x1189540: ("g_defaultServerPort", "int"),
        0x11A1E3D: ("g_serverEpisodeStreamingReady", "bool"),
        0x1111108: ("g_clientCharacterManager", "NLCharacterManager *"),
        0x1111110: ("g_serverCharacterManager", "NLCharacterManager *"),
        0x1115258: ("g_clientStreamingPositions", "NLStreamingPositions *"),
        0x1115260: ("g_serverStreamingPositions", "NLStreamingPositions *"),
        0x1166F10: ("g_playerCameraRig", "NLPlayerCameraRig *"),
        0x118FD20: ("g_playerDeathManagerFlowType", "unsigned int"),
        0x1188F68: ("g_weaponRayActionFlowType", "unsigned int"),
        0x1166F18: ("g_activeCameraIndex", "int"), 0x1166F28: ("g_playerCamera", "void *"),
        0x1190260: ("transitionToLobby", "unsigned int"), 0x1190264: ("transitionToLoadWorld", "unsigned int"),
        0x11902D0: ("actionPLMConstrained", "unsigned int"), 0x11902F8: ("actionJumpPointStarted", "unsigned int"),
        0x11902FC: ("actionJumpPointFinished", "unsigned int"),
        0x1190258: ("transitionAdvance", "unsigned int"), 0x1190288: ("transitionToMainMenu", "unsigned int"),
        0x1190278: ("transitionResumeGame", "unsigned int"), 0x1190284: ("transitionLeaveLobby", "unsigned int"),
        0x1190274: ("transitionPauseMultiplayer", "unsigned int"),
        0x11902AC: ("actionPreUpdate", "unsigned int"), 0x1190218: ("stateInGame", "unsigned int"),
        0x1190214: ("stateLoadingJumpPoint", "unsigned int"), 0x1190224: ("stateAnimationPreview", "unsigned int"),
        0x1190220: ("statePauseMultiplayer", "unsigned int"),
    },
    UI: {0x133808: ("g_pageRecords", "NLViewRecord *")},
    NET: {0xDF410: ("g_loopbackReadLimit", "size_t")},
}

# Hex offsets identify register definitions relative to the function entry;
# sNN is the decimal Hex-Rays stack offset. Optional types follow a colon.
# These locators survive renaming and module rebasing, unlike v5/v6 names.
LOCALS = {
    EXE: {
        0x2EBFF0: "10=episodeIndex",
        0x2EC6C0: "65=departingEpisode 2d8=entitySpawner",
        0x4CE7C0: "97=currentStateID",
        0x4CE990: "4=selectedOverride",
        0x500E40: "4c=layerCount 7b=insertAt a9=record:NLLayerRecord* b1=networkRole cd=layerStorage 160=pathChar 168=pathEnd 16b=pathHash s32=readyCallback",
        0x5013A0: "29=layerManager:NLLayerManager* 46=pathCount 2bd=layerRecords",
        0x537DE0: "11a=sourceObject 1db=sourceEntity:NLEntity* 1de=transformType 26f=streamingPosition 354=primaryCharacterHandle",
        0x5927C0: "8e=resourceState:NLAbilityResourceState* 92=energyDeficit 9b=publishedData:NLHUDAbilityResource* a4=currentEnergy ac=maximumEnergy 199=resourceBinding",
        0x592B50: "2d=viewBinder:NLUIBinder* 44=previousBinderMode",
        0x5EF8C0: "38=listenerIndex 47=listenerOffset",
        0x33E5E0: "1c=victimFactionType 2d=victimFactionState 73=sourceObject 80=sourceHandle b9=objectManager ca=handleIndex d0=handleGeneration 115=sourceFactionState s32=victimFaction s104=sourceID",
        0x33F260: "2ed=receiverContent 377=damageType s136=lookupID s168=victimEntity:NLEntity*",
        0x359780: "67=abilityHolstersWeapon 82=holstered 91=weapon:NLComponent*",
        0x3542E0: "1c=playerModePin 58=boostPin 92=launchPin d5=meleePin 116=slamPin 157=shieldHolsterPin 198=shieldActivePin 1e0=compelPin 219=deadPin 441=canAddPin 4de=addPin 57b=removePin 61b=canAddActivePin 6bb=addActivePin 75b=removeActivePin 7fb=insertActivePin 89b=hasItemPin 93b=hasActivePin 9db=getItemsPin a7b=getActivePin b1b=activeWeaponCountPin bbb=equipFirstPin c5b=equipNextPin cfb=unequipPin d9b=equipAtIndexPin e3b=shotFiredPin edb=hasAmmoPin f7b=refundPin 101b=notifyChangedPin",
        0x3978E0: "1f=equippedPin 7c=aimPin ff=useEffectOriginPin 142=firePin 1e4=trailsPin 281=projectilePin 30b=refundPin 3a8=whizzByPin",
        0x399480: "18a=weaponEntity:NLEntity* 245=rayOrigin 328=sourceHandle 371=shooter:NLEntity* 39e=shooterGroup 3a9=sourceScene:NLPhysicsScene* b0a=rayGroup b0f=rayScene:NLPhysicsScene* b64=rayEnd s112=shotOrigin:NLVec3 s288=rayWidth s292=rayRange s472=rayHit:NLPhysicsQueryHit",
        0x39A520: "da=shooterState:NLEntity* dd=objectManager ff=weaponType 109=weaponState 16a=rayHit 356=hitObject 9e1=damagedEntity:NLEntity* 9ff=sourceEntity:NLEntity* s216=shotTransform:NLTransform s472=impactTransform:NLTransform",
        0x349C70: "51=receiverType 5b=receiverState 7b=receiver:NLDamageReceiver* 87=bodyState:NLComponent* 89=hitGroup 93=bodyType b2=sourceID s96=damageEvent:NLDamageEvent",
        0x4D2760: "5e=encounterContent 66=connections",
        0x4D2850: "34=activeIt 45=activeEnd 56=activeHandle 8f=inactiveIt 9c=inactiveEnd ad=inactiveHandle s64=removedHandle",
        0x4D2A80: "17=activeIndex 19=activeCount 25=activeItems 32=activeSlot 88=activeCapacity a6=grownActiveCapacity 1a2=characterHandle 1d1=inactiveCount 1db=inactiveItems 209=inactiveCapacity 22b=grownInactiveCapacity 242=inactiveAllocation 479=inactiveIndex 48d=inactiveSlot",
        0x4D3150: "18=encounter 3e=removedCount 49=remainingNotifications 7d=encounterContent",
        0x4D3010: "11=changedCount 14=ownerRole 2e=managerOffset 45=characterManager 4d=reference 58=endReferences 84=character:NLEntity* 9c=characterFlags s96=removed s104=ownerID",
        0x2D0040: "19=encounterEntity:NLEntity*",
        0x128760: "d=entry:NLFactionEntry* 17=end:NLFactionEntry*",
        0x1287C0: "d=entry:NLFactionEntry* 17=end:NLFactionEntry*",
        0x110540: "26=registrationFlags 29=character:NLEntity* 42=primaryHandle 5a=inventoryType 7b=componentIt 87=componentsEnd 90=healthType 94=component 9d=componentType",
        0x24CF50: "fa=currentFrame:NLCharacterInputFrame* s40=sampledInput:NLCharacterInputFrame s160=flowUpdateScope",
        0x24D1A0: "5b=nextHistoryIndex 69=oldestHistoryIndex",
        0x24D690: "15=observing 73=inputType 7d=avatarInput:NLCharacterInputState* 83=inputState:NLCharacterInputState* b5=blueprintType c0=blueprint ec=localInput:NLCharacterInputState*",
        0x336860: "2cf=inventoryDown 2d5=cameraRig 2fe=cameraRotationZ 302=cameraRotationXY 30d=cameraPositionXY 31b=cameraPositionZ s32=cameraRotationW s48=cameraMatrix:NLCameraMatrix",
        0x52AAC0: "38=bufferedCount a5=currentInput:NLCharacterInputFrame* 105=jumpPressed 111=weaponSwitched 11c=inventoryDown 127=inventoryLeft 133=inventoryRight 13f=inventoryUp 14a=dodgePressed 156=crouchPressed 162=cameraRotationXY 237=cameraRotationW 243=cameraRotationZ 26b=cameraPositionXY 280=cameraPositionZ 2d9=outputPin 321=emptyOutputPin s32=decodedInput:NLCharacterInputFrame",
        0x543880: "8d=ownerBits 91=clockOffset c2=selectorEntity:NLEntity* f2=cameraPosition 11c=cameraRotation 344=physicsScene:NLPhysicsScene* 8cc=lookupID a80=directionOutput",
        0x4B8830: "7f=primaryCharacter:NLEntity* 16e=tailCameraNode 2dc=firstPersonCameraNode 6bb=serverManagerOffset 6d7=serverCharacter:NLEntity* 6e3=selectorType 6f3=targetSelector:NLTargetSelector*",
        0x4CA930: "20=player:NLServerPlayer* 31=playersEnd:NLServerPlayer* 3e=playerController:NLServerController* 54=entry:NLRespawnEntry*",
        0x4CAA70: "15=serverSession:NLServerSession*",
        0x4CAAD0: "61=nextSpawnIndex 6b=spawnOffset 6f=spawnTransforms 141=objectManager 149=spawnedAvatar:NLEntity* 15a=entityIndex s32=avatarHandle s40=spawnResultHandle s80=spawnPose:NLTransform",
        0x4CACD0: "21=clockOffset 43=tickSeconds 4c=entry:NLRespawnEntry* 7e=despawnRemaining 9c=despawned bc=respawned 120=queuedCount 124=entryIndex 128=nextIndex",
        0x4CB9B0: "1d=oldEntries 20=insertAt 39=newCapacity 4c=storage 55=copyTo 5c=newEntry 77=oldBytes s64=copyEnd s72=copyBegin",
        0x58B9A0: "s40=typeDescription s48=typeHandle s56=field:NLModelField",
        0x58D2B0: "58=hudView 67=healthBinder e8=hudModeBinder 169=areaIntroBinder",
        0x58EC60: "1d=nativeHudView 27b=primaryHandleValue 34e=primaryEntity:NLEntity*",
        0x58F7E0: "31=characterHandle 3f=healthState 50=beingHealed 99=currentHealth a2=maxRegenHealth ab=minimumRegenAmount ba=managerOffset d7=objectManager df=character:NLEntity* e9=handleIndex 155=hudHealth:NLHUDHealth* 1c0=refreshHealth 1dc=remainingVisibility 251=healthBinding",
        0x58FAB0: "86=deathView:NLView* 97=viewBinder:NLUIBinder* 9d=eventBinder:NLUIBinder* s48=deathHint:NLString32",
        0x412970: "9=primaryCharacter:NLEntity* f=objectManagerOffset 23=characterManagerOffset 5b=objectManager 68=handleIndex",
        0x592180: "2d=viewBinder:NLUIBinder* 44=previousBinderMode",
        0x592BF0: "s40=typeDescription s48=typeHandle s56=field:NLModelField",
        0x5A8EF0: "s40=typeDescription s48=typeHandle s56=field:NLModelField",
        0x5A92D0: "54=equippedComponent 59=weaponComponent:NLComponent* 67=weaponOwnerID 74=weaponType a4=objectNumber bd=networkRole fc=weaponEntity:NLEntity* 107=weaponHandle 11d=managerOffset 17d=playerAiming 194=viewBinder:NLUIBinder* 19a=eventBinder:NLUIBinder* 1f2=weaponBinding s96=lookupID",
        0x5A94F0: "1b=profileIndex 6c=maxSpread 97=profileCount 22a=valuesChanged 24a=currentEnergy 25d=energyCapacity 316=reloadTime 356=hasAmmo 370=boostAmount 390=maxBoostAmount 3b1=switchToTime 3c9=timeBetweenShots 3fe=ammoCapacity 41b=liveProjectileCount",
        0x5A9940: "8e=clientManagerOffset ab=clientAvatar:NLEntity* c2=serverManagerOffset dc=serverEntity:NLEntity* e2=serverAvatar:NLEntity* 11c=weaponOwnerID 12c=weaponType 175=networkRole 1b5=weaponEntity:NLEntity* 1c0=weaponHandle 215=cameraType 229=selectorType 233=selector:NLTargetSelector* 295=componentsEnd 29e=weaponComponent:NLComponent*",
        0x5A9E10: "2d=viewBinder:NLUIBinder* 44=previousBinderMode",
        0x2903D0: "104=networkRole 12f=speakerEntity:NLEntity* 166=secondsPerFrame s120=speakerID",
        0x290CA0: "36=dialogue:NLDialogueLine* 46=firstLine 90=durationSeconds 99=line:NLSubtitleLine* a6=linesEnd:NLSubtitleLine* ca=markerIndex d9=markerFrames e3=markersEnd fa=markerFrame s96=newMarker s104=insertAt",
        0x54A520: "24=definitionCount 28=definitionIndex 30=enabledTrackCount 37=storageBytes 47=trackDefinition 58=disabled 97=trackPointers ee=trackStorage f8=nextTrack 11c=definition 135=track:NLTimelineTrack*",
        0x54B300: "1c=timelineOwnerID c0=timelineState:NLTimelineState* d7=managerIndex f0=timelineManager s80=timelineID s88=ownerID",
        0x557B10: "22=eventIndex 3e=definitionCount 9e=storageBytes aa=definitionIt 12f=eventStorage 151=eventDefinition 162=eventKind 196=event:NLTimelineEvent* s136=storageCursor",
        0x558860: "17e=animationEvent 2dc=animationSourceType 35d=skipMarkerEvent 97b=resourceType",
        0x5C6D80: "216=subtitleInfo 2ea=speakerName 376=dialogue:NLDialogueLine* 38f=lineIndex 39a=playbackSeconds 39f=line:NLSubtitleLine*",
        0xA13E20: "99=openBracket b5=dash 15d=startSeconds 18e=closeBracket 236=endSeconds 26d=nextBracket 3a2=newLine:NLSubtitleLine* 3d5=tabIndex 464=parsed",
        0xA14300: "2a=stringTable 49=localizedText 6e=insertAt:NLSubtitleLine* e4=defaultLine:NLSubtitleLine* s64=oldEnd",
        0xA14440: "21=newCapacity 53=insertIndex 66=newStorage:NLSubtitleLine* 78=newLine:NLSubtitleLine* a3=copyDestination:NLSubtitleLine* c2=oldEnd:NLSubtitleLine* 11e=destroyIt:NLSubtitleLine* s80=rangeEnd s88=rangeBegin",
        0xA145D0: "28=sourceLine:NLSubtitleLine*",
        0x346A20: "13=normalizedHealthPin 4a=deathPin 72=maxHealthPin 9d=invulnerablePin c9=immortalPin 14c=healthPin",
        0x346F80: "62=deadEntity:NLEntity* s48=eventName s208=enemyDeathEvent",
        0x2C7F00: "37=clampedHealth",
        0x98290: "21=insertAt:NLCallback* 3c=newCapacity 5c=newCallbacks:NLCallback* 5f=insertOffset 63=copyDestination 82=oldEnd:NLCallback* s80=copyEnd s96=copyBegin",
        0xDE530: "c=removedCount 14=listenerIndex 25=listenerOffset 51=nextIndex 6d=remaining 70=sourceOffset 7b=source:NLCallback* 7f=destination:NLCallback* a1=sourceEntry:NLCallback* a5=destinationEntry:NLCallback*",
        0x191E30: "2c=definition:NLOutfitDefinition* 3a=definitionsEnd:NLOutfitDefinition* 88=entry:NLOutfitEntry* 8c=defaultOutfitID 96=entriesEnd:NLOutfitEntry* b8=objectOwner",
        0x196620: "24=insertionPoint 3e=newCapacity 4e=allocation 54=entryStatus 5d=newStorage 64=copyDestination 67=insertedEntry:NLOutfitEntry* s80=copyEnd s104=copyBegin",
        0x1A4730: "2b=eventParameters 51=actualClass 60=expectedTypeID",
        0x1A4980: "d=state 17=actualClass 3c=fallbackClass 59=actualTypeID",
        0x30C7F0: "86=realElapsed 91=scaledElapsed ac=frameDelta 115=inputClient 156=hasAvatarInput 159=inputController 17a=inputFrame s80=preUpdate:NLPreUpdateParameters",
        0x30CC80: "95=singlePlayer 9d=clientSystems b4=serverSystems 140=sessionName 16e=nameLength 18d=introducer 1a1=introducerStorage 213=advertisedServers 219=candidateServer 2c5=resolvedAddress 2ff=newSession:NLClientSession* s32=onStarted:NLBoolCallback s48=onStopped:NLBoolCallback s80=advertisedName:NLString64 s176=advertisedAddress:NLPath s464=serverAddress:NLNetworkAddress",
        0x30D090: "b=ownedSession 2d=serverRunner",
        0x30D110: "27=newSession:NLClientSession* 2a=localServerAddress",
        0x339390: "103=lowFrequencyGamepad 11f=highFrequencyGamepad 191=platformServices 1aa=developmentServices 1b3=eventServices 1c7=rpcManager 6bc=vsyncEnabled",
        0x339CD0: "26=renderState 8e=debugShapes c4=transport 1f9=screenEffects 216=shapes 256=screenColor 268=fadeShapes s144=fadeColor",
        0x33A7E0: "f3=anyAddress 128=serverPort 12f=platformServices 14a=joinResult 33b=singlePlayerUpdate 3bd=singlePlayerClient 4ac=multiplayerUpdate 4bc=multiplayerTickInterval 554=multiplayerClientStorage 688=rpcDispatcher s80=onConnected:NLCallback s120=localHost:NLPath s408=remoteHost:NLPath s784=platformConfig s880=serverAddress:NLNetworkAddress s1048=localAddress:NLNetworkAddress",
        0x33B000: "s32=worldUpdateListener:NLIntervalCallback",
        0x33B050: "10=listenerIndex ca=rpcDispatcher dd=rpcProxy f9=rpcStub 196=updateLogic 1c1=listenerOffset",
        0x33B250: "1a=listenerIndex 26=listenerOffset",
        0x33B2D0: "b=listenerIndex 1a=listenerOffset",
        0x33B9D0: "1e=actualClass 43=fallbackClass 60=actualTypeID",
        0x33BA70: "1e=actualClass 43=fallbackClass 60=actualTypeID",
        0x3A93E0: "7b=playSoundHandler 10e=uiEventHandler 1a1=anyKeyHandler 234=systemInfoHandler 286=subtitleView 289=subtitles 29c=subtitleBinder 309=localeView s32=memberCallback s64=eventName:NLString64",
        0x3A9750: "45=pageMethods 6c=subtitleView 81=profileSettings b2=textLocaleUnchanged e1=voiceLocale 109=localeChanged",
        0x3A98C0: "c=inputMappings 45=platform 48=platformView 54=platformBinder 5b=platformWriter b5=gameView c1=gameBinder c7=gameWriter fe=gameRoot 102=gameNode 122=gameRight 12c=gameParent 159=gameLeft 1b1=menuView 1bd=menuBinder 1c3=menuWriter 1fa=menuRoot 1fe=menuNode 21e=menuRight 228=menuParent 259=menuLeft",
        0x3A9D60: "15=menuActions 1f=remainingActions 24=eventMapping 28=actionIndex",
        0x3A5790: "81=listener a5=listenerPosition a9=closestDistanceSquared b2=enemiesInCombat 108=primaryCharacter 11a=characterComponent 1bf=enemyEntity 239=objectNameHash 618=dialogueVariables 652=closestEnemyDistance 6d4=countText 7e5=distanceText",
        0x3A6410: "44=clampedParameter 75=worldParameter b1=reciprocalDuration 182=worldSimulation 18e=normalizedTimeOfDay",
        0x424710: "53=networkRole 6d=taggedPlayer 74=taggedPlayersEnd 94=playerEntity a2=transformType ad=transformComponent s32=taggedPlayers:NLVector s64=spawnTransform:NLTransform s96=teleportTarget:NLTransform s128=teleportSource:NLTransform",
        0x4327B0: "7=client d=callbackReceiver 2a=connectedClient",
        0x432800: "7=client d=callbackReceiver 2a=failedClient",
        0x432850: "7=client 28=disconnectedClient",
        0x432940: "87=client 8a=latestReceivedFrame c9=frameLag d0=sampleIndex d3=oldestSample d7=advanceReadIndex 105=acknowledgingClient",
        0x434D00: "22=networkStep 59=availableTime 6f=scheduledSteps",
        0x434D90: "65=startCounter 96=startTicks b0=stepsRun 10c=excessSteps 139=elapsedTicks",
        0x46C130: "11=server 25=peerOffset",
        0x46CA20: "38=oldestRetainedFrame 3e=pendingFrame 4c=slotToStash 62=frameToStash c1=peer c8=toFrame ce=slot d6=enabledManagers 11b=fromFrame 15d=packetBytes 167=inputFrame 17c=transport s40=packet",
        0x4B8170: "e=cameraRig 27=ownerOffset 43=objectManager 5a=entityIndex 75=primaryCharacter 8b=transformType 9c=transformComponent 2d1=cameraComponentType 2db=playerCameraComponent",
        0x4D77C0: "1f=transport a7=cancelView 116=pauseSession 11f=pauseRPC 1de=backView 33d=hudCharacter 340=componentType 34a=characterComponent 4a1=menuSession 4aa=menuRPC",
        0x4D7CD0: "302=actionParameters 318=actionClass 328=expectedTypeID 34a=preUpdate:NLPreUpdateParameters* 8ee=loadAction b39=pauseSession b42=pauseRPC c0f=clientStateID c68=serverStateID s88=worldName:NLString32 s136=episodeName:NLString32",
        0x4D9020: "41=lockWasHeld 58=locationIndex 11f=activeLocations 12e=videoFactory s64=videoLocations s72=backoff",
        0x4D91A0: "64=videoFactory",
        0x4D9540: "69=session 72=serverRPC s32=menuClosedListener:NLCallback",
        0x4DB520: "17=transport",
        0x4DB5D0: "104=savedEpisode 109=savedJumpPoint 197=saveJumpPoint 19e=saveEpisode 1a5=saveWorld 1ce=jumpPoint 1da=episode 1e8=world s80=onLoaded:NLCallback",
        0x4DB8D0: "53=localSession 6d=notifySession 76=serverRPC cf=loadedSession e9=readySession f2=readyRPC s32=loadingMode s48=nextParameters:NLLoadingParameters",
        0x4DBA00: "e=session 28=notifySession 31=serverRPC",
        0x4DBF40: "64=transitionIndex 6e=queuedParameters 87=actualClass 97=expectedTypeID ba=scratchBuffer s56=writer s960=parameterStream:NLStream s1296=reader",
        0x4DC9D0: "54=loadAction s72=emptyJumpPoint s104=inlineText s128=parameters:NLLoadingParameters",
        0x4DCB20: "65=session 77=resolvedHost b7=rosterSession e3=selectionSession s32=listener:NLCallback s64=hostAddress:NLNetworkAddress",
        0x4DCC50: "42=pageNotReady",
        0x4DCD70: "3d=rosterSession 69=selectionSession s32=listener:NLCallback",
        0x4DCE10: "a=onDisconnected s32=listener:NLCallback",
        0x4DCE80: "s40=parameters:NLMenuParameters s56=listener:NLCallback",
        0x4DCF10: "s40=parameters:NLMenuParameters s56=listener:NLCallback",
        0x4DCFA0: "25=session 2e=serverRPC",
        0x4DCFF0: "15=session 1e=serverRPC",
        0x4DD030: "d=session 16=serverRPC s56=selectedMode",
        0x4DD060: "60=callbackReceiver s32=onLeaveComplete:NLCallback",
        0x4DE160: "91=menuReceiver s40=onReady:NLCallback",
        0x4DE2F0: "82=hostParameters ac=joinParameters s64=parameters:NLSessionParameters",
        0x4DE3E0: "77=request 8c=requestClass 9c=expectedTypeID be=levelRequest:NLSessionAction* 106=loadAction s80=parameters:NLLoadingParameters",
        0x4DE580: "s32=listener:NLCallback",
        0x4DE790: "65=streamStorage 79=saveStream s56=listener:NLCallback",
        0x4DEAA0: "69=singlePlayerParameters 9f=multiplayerParameters s80=parameters:NLSessionParameters",
        0x4DEC10: "65=loadParameters s64=parameters:NLSessionParameters",
        0x4DECB0: "5e=hostParameters s64=parameters:NLSessionParameters",
        0x4DED40: "s48=parameters:NLSessionParameters",
        0x4DEDB0: "102=menuReceiver s32=onDestroyed:NLCallback s48=onCreated:NLSessionCreatedCallback s64=jumpPointName:NLString32 s128=episodeName:NLString32 s192=worldName:NLString32",
        0x4DEF40: "40=failureReason",
        0x4DFDD0: "64=transitionIndex 6e=queuedParameters 81=actualClass 90=actualTypeID bb=scratchBuffer s64=writer s968=parameterStream:NLStream s1304=reader",
        0x4E1DC0: "8c=activeLocations 95=location ad=videoFactory s32=listener:NLCallback s64=videoLocations",
        0x4E1E90: "5b=videoFactory s32=listener:NLCallback",
        0x4E1F30: "s48=parameters:NLLoadingParameters",
        0x4E2E30: "7d=appDataDirectory 195=platformServices s136=platformOptions s2568=profilePath:NLPath",
        0x4E48C0: "52=userServices 74=validationServices ca=padIndex 104=requestedGamepad 107=signInServices 126=signInRequest 141=continuation 159=continuationStorage 16e=continuationDeleter 18f=requestHandle 1a5=requestStorage 1bc=requestDeleter 219=profilePadIndex 21b=inputPadIndex 232=confirmPad 259=startPad 28c=gameWindow 295=mouse 2d1=primaryUserServices 2e5=profileServices 314=selectedPadID 333=profilePad 354=matchedPad s48=primaryUser s56=activeUser",
        0x4E4DD0: "5d=hasPendingEvent 7a=inputMachine a4=lastActionIndex ae=eventParameters c3=actualClass d3=expectedTypeID f3=loadingParameters 134=soundManager 17d=primaryUserServices 191=profileServices 1bf=profileState s32=primaryUser s208=defaults:NLLoadingParameters",
        0x4EAF90: "3f=session 185=saveJumpPoint 18c=saveEpisode 193=saveWorld 1c8=jumpPoint 1d4=episode 1e2=world s80=onLoaded:NLCallback",
        0x4EAE50: "78=actionParameters 91=actionClass a1=expectedTypeID bd=loadResult s48=parameters:NLLoadingParameters",
        0x4EB1F0: "10=session",
        0x4EBB40: "43=loadAction s80=parameters:NLLoadingParameters",
        0x4EBC10: "9c=serverPort a3=introducerStorage c3=introducer e0=callbackStorage s32=listener:NLCallback",
        0x4ED7D0: "e=session",
        0x508A20: "7b=visibilityEnvironment a3=freeCameraMoved ae=vectorBlur s32=frameCommand:NLBeginFrameCommand",
        0x5ACF40: "16=listenerIndex 2e=listenerOffset",
        0x5ACFC0: "10=listenerIndex 25=listenerOffset",
        0x5AD030: "b=listenerIndex 1d=listenerOffset",
        0x5AD090: "b=listenerIndex 1d=listenerOffset",
        0x5AD0F0: "26=view 32=viewBinder 39=eventWriter",
        0x5AD1A0: "15=view 21=viewBinder 28=eventWriter 8b=playerName:NLString64* 99=playerNamesEnd:NLString64*",
        0x5AD5C0: "90=selectLevelHandler 123=selectModeHandler 1b6=startHandler 242=exitHandler s40=memberCallback s72=eventName:NLString64",
        0x5AD8D0: "1b=hostControls 2f=view 3b=viewBinder 42=eventWriter 81=listenerIndex 8b=listenerOffset",
        0x5AE0D0: "s48=emptyName",
        0x5AEAB0: "47=graphicsView 65=controlsView 83=audioView a1=gameplayView bf=interfaceView 137=restartCheckpoint 1c3=restartLevel 24f=resumeGame 2db=quitOrExit 362=newGame 3f5=continueGame 50d=saveOptions 599=levelSelected 62c=missionSelected 6bf=createServer 74b=joinServer 7de=connectToServer 86a=quitToSplash 8b5=profileView s40=callbackStorage s88=eventName:NLString64",
        0x5AF3B0: "4e=isPause 72=saveAvailable 7c=demoMode a8=hasMissions d8=mainView 15d=overrideLevelsLoaded 184=levelDefinitionsPath 1e6=levelsLoaded 20c=levelView 218=levelBinder 21e=levelWriter 28a=level 28f=levelsEnd 2d8=missions 2ee=missionView 2fa=missionBinder 300=missionWriter 326=missionCount 366=missionsEnd 36a=mission 3b4=levelStorageFlags 3b9=levelToDestroy 3cb=levelStorageEnd 419=missionStorageFlags 42c=missionStorageEnd 435=missionToDestroy 47e=pauseView 4f0=notificationView 4fc=notificationBinder 502=notificationWriter s56=menuOptions:NLMenuOptions",
        0x5AFA90: "15=profile 55=messageView 79=listenerIndex 88=listenerOffset",
        0x5AFB50: "b=listenerIndex 1d=listenerOffset",
        0x5AFBB0: "b=listenerIndex 1d=listenerOffset",
        0x5AFC10: "b=listenerIndex 1d=listenerOffset",
        0x5AFC70: "b=listenerIndex 1d=listenerOffset",
        0x5AFCD0: "b=listenerIndex 1d=listenerOffset",
        0x5AFD50: "31=listenerIndex 40=listenerOffset s32=loadJumpPointLayer",
        0x5AFDE0: "67=listenerIndex 10b=listenerOffset s64=jumpPoint:NLString64 s160=episode:NLString64 s256=world:NLString64",
        0x5AFF70: "b=listenerIndex 1d=listenerOffset",
        0x5AFFD0: "42=listenerIndex 4c=listenerOffset s48=hostAddress:NLNetworkAddress",
        0x5B0080: "54=listenerIndex 5e=listenerOffset s48=hostAddress:NLNetworkAddress",
        0x5B0540: "33=profileBinder",
        0x5B0CA0: "2a=viewBinder 30=eventWriter s40=typeDescription s48=typeHandle s56=field:NLModelField",
        0x5EF510: "35=sameWorld 88=emptyJumpPoint f5=loadAction",
        0x5F03C0: "48=jumpPointsPath 84=rootObject 24d=found s600=document",
    },
    CORE: {
        0x77540: "2a=managerOffset 5b.rdx=spawnedEntity:NLEntity* 5e=role",
        0x80D60: "e=playerCount 14=capacity 1a=players 56=newStorage",
        0x814D0: "58=spawnList 6b=spawnRotation 84=nextSpawnIndex ad=modeContent",
        0x81AA0: "18=scoreIt 22=modeState 29=scoresEnd 30=roundContent 6e=joinedPlayers 75=joinedEnd 7e=victimController e4=winningState ef=controllers f6=controllersEnd s64=respawnController s72=deadAvatar",
        0x8A810: "4b=spawnList 51=transforms 7d=spawnCount 102=modeContent",
        0x8FF60: "f=role 1d=clockOffset 46=currentTime",
        0x8FFF0: "s48=killerID s56=lookup s64=avatarEntry s112=victimID s120=deadAvatar s128=scoringAvatar s136=deadController",
        0x900F0: "1=scoreState 8=entryIndex",
        0x90140: "s48=avatarID",
        0xFF2B0: "2b=useSave s48=loadAction s56=episodeName s88=episodeBuffer s152=jumpName s184=jumpBuffer s248=saveSlot",
        0x143D60: "a=boneIndex 21=attachmentState 29=parentSkeleton 50=itemSkeleton 64=boneHashes 70=boneCount 72=remainingBones 97=mapping",
        0x143E80: "17=parentStorage 42=parentPose 47=itemStorage 4d=boneCount 53=currentBuffer 6b=itemBone 80=mappedBone s32=bonePose:NLTransform",
        0x1441E0: "64=currentTransform 68=previousTransform 1c6=itemStorage 186=interpolatedPosition 409=secondaryStorage s96=nozzlePose:NLTransform s128=shellPose:NLTransform",
        0xDCC80: "1f=rayDirection 8e=rayOrigin ba=rayLayer dc=inverseLength s64=castEnd:NLVec3 s80=castStart:NLVec3",
        0x19DD00: "c7=selectedSlot s32=rpcFromSave s48=loadAction s56=episodeName s88=episodeBuffer s152=jumpName s184=jumpBuffer s248=saveSlot",
        0x775F0: "21=lookupEntity:NLEntity* 27=spawnedEntity:NLEntity* 2e=instanceHandle 44=managerOffset 61=objectManager 6e=entityIndex s56=lookupID",
        0xEC420: "25=sizeField 46=cursorOffset 50=encodedSize 6d=payloadBytes",
        0x1337F0: "s48=componentID",
        0x19E240: "10=player:NLServerPlayer* 24=playersEnd:NLServerPlayer*",
        0x1BFA30: "41=parentWorld:NLTransform* 4f=worldRotation 10a=worldPosition 179=localRotation 1ed=newPosition",
        0x1BFC70: "41=parentPreviousWorld:NLTransform* 4f=worldRotation d7=worldPosition de=previousLocal:NLTransform* 14a=localPosition 17c=localRotation 1f0=newPosition",
        0x11E400: "5f=ragdollType b0=worldPosition s32=teleportPose:NLTransform",
        0x11E5A0: "46=previousPose:NLTransform* 71=currentPose:NLTransform* s32=bodyPose:NLTransform",
        0x11FF40: "66=interpolation ec=renderUpdatePin 107=collisionPackage:NLCollisionPackage* 34d=packageRotation 350=packagePosition 36a=renderOutput:NLTransform* 6e8=currentRoot:NLTransform* 714=previousRoot:NLTransform* 75a=renderPosition 837=renderRotation",
        0x14F960: "56=bonesMoving 9c=transformMoving b0=needsVariableUpdate",
        0x14FA90: "42=interpolation 47=previousConnected 5d=previousPose:NLTransform* b5=renderPosition 18d=renderRotation s32=localToWorld:NLCameraMatrix",
        0x1505D0: "90=worldRotation 1ce=renderObjectWrapper s32=localToWorld:NLCameraMatrix",
        0x22320: "22=evaluatorStorage 48=evaluator 77=boneStorage 83=mixerStorage 13e=wordsEnd 142=uninitializedWord 1ae=flowConnections 1db=eventRevision 1e1=eventInterpolator 244=curveNames 24e=curveNameData s128=animationID",
        0x22780: "87=clientPredicted 8b=replicatedState f7=boneStorage 107=worldTransform 238=currentBoneBuffer 2e1=needsTrajectory 30c=timeInstanceOffset 32b=tickInterval 35e=useReplicatedState 360=mixerState 3b7=resetPoseHistory",
        0x3FBC0: "1d=sendLock 4c=headerStream 66=methodStream",
        0x405A0: "43=sendLock 72=headerStream 8c=methodStream 10f=payloadStream s48=selectedWorld:NLLevelName s208=selectedEpisode:NLLevelName s368=writer",
        0x408C0: "36=sendLock 65=headerStream 7f=methodStream a2=payloadStream s32=selectedMode s56=writer",
        0x1109E0: "47=lookupEntity:NLEntity* 4d=avatar 54=entityHandle 6a=ownerOffset 87=objectManager 94=entityIndex s48=lookupID",
        0x110AA0: "70=freeCallbackStorage s32=capture:NLAvatarAssignment s64=deferredCallback:NLDeferredAvatarCallback s120=callable s176=singlePlayerFlag",
        0x110B40: "47=lookupEntity:NLEntity* 4d=listenerIndex 54=instanceHandle 5f=listenerOwnerOffset 7d=predictionOwnerOffset 90=predictionObjectManager 98=predictionTarget:NLEntity* a4=entityIndex f6=listenerObjectManager fe=boundAvatar:NLEntity* 108=boundIndex 131=isSinglePlayer 13a=listenerOffset s64=lookupID",
        0x110CC0: "15=listenerIndex 55=lookupEntity:NLEntity* 60=instanceHandle 6a=ownerOffset 86=objectManagerOffset 99=objectManager a6=entityIndex ac=generation cf=avatarManager dc=previousAvatar:NLEntity* 100=listenerOffset",
        0x1354D0: "46=writeIndex 5e=queueSlot 69=sequenceDifference 72=nextIndex s48=queuedAction s56=parameterOffset s64=inlineParameters",
        0x14D670: "96=sessionNameSeed",
        0x19EB50: "1=player:NLServerPlayer* 12=playersEnd:NLServerPlayer*",
        0x19ECD0: "10=player:NLServerPlayer* 24=playersEnd:NLServerPlayer*",
        0x1A49D0: "19=boundEntity:NLEntity* 1e=handle 4c=objectManager 54=avatar:NLEntity* 5e=entityIndex 98=player:NLServerPlayer* a9=playersEnd:NLServerPlayer* c1=replicatedHandle e6=replicaManager ee=replica:NLEntity* f8=replicaIndex 149=queuedInputCount 16b=queuedInput s64=clientAvatarID",
        0x1BF690: "b=previousRotation 11=previousPosition 3a=nextPosition s32=transformCopy:NLTransform",
    },
    UI: {
        0x35E0: "44=loadedCount 55=acquiredResource 5a=pageResource 71=freeIndex 73=recordCount a6=record:NLViewRecord* 198=documentURL 1b0=createdView 209=recordBegin 210=activeRecord 25e=recordsEnd 33d=failedRecord:NLViewRecord* s224=resourceGroupName:NLString32",
        0x3F30: "3c=refreshRecord 4d=refreshEnd 76=record 87=recordsEnd 165=view 1aa=viewFence 1c2=systemFence s64=visibilityCommand:NLViewVisibilityCommand s96=frameCommand:NLViewFrameCommand",
        0x86B0: "e3=fullResourcePath s40=resourceKey",
        0x8950: "a=renderer 2c=height 31=width s48=renderWidth s52=renderHeight",
        0x89B0: "5c=batchesBegin 7f=batchesEnd a2=batchEntry f5=batchEnd 106=resourceBatch 155=resourceEntriesEnd s64=rangeEnd s72=rangeBegin",
        0x8B60: "89=allocatedHandler 8f=versionHandler 100=binder s48=eventName:NLString64",
        0x8CF0: "s32=loadEvent s64=renderCommand s80=nativeView",
        0x9240: "2b=nextBinding:NLBinding* 8b=binding:NLBinding* 9c=kind d0=bindingHandle s64=insertPosition",
        0x9870: "2b=entries 48=entriesEnd s64=sortEnd s72=requestedGroup s80=sortBegin s88=foundEntry:NLPageBatchEntry*",
        0x2AFC0: "3d=resourceResponse a4=requestURL 27a=basePrefixIndex 29c=relativePath 37d=openedFile 380=fontFile 39f=byteCount 3ed=fontBytes 3f3=responseBytes 405=resourceIterator 40c=resourcesEnd 419=pageResource:NLPageResource* 432=fileEntry:NLPageResourceEntry* 447=filesEnd:NLPageResourceEntry* 54b=streamedTexture 59e=textureFormat s152=releaseResponse:NLResponseCleanup s512=assetPath:NLPath s800=decodedPath:NLPath s1600=decodedText",
        0x2B750: "32=acquiredResource 3c=pageResource:NLPageResource* 45=insertionPoint 64=newCapacity 77=allocation 80=copyDestination 87=insertedResource 92=oldCount be=tailCount c5=oldData s96=copyEnd s120=copyBegin",
    },
    NET: {
        0x12760: "57=threadInitEpoch 1c8=bracketedLength 1cf=plainLength 24a=hostMatchCount 251=hostMatch 2a1=parsedHost 31c=portMatchCount 323=portMatch 373=portSubstring s240=sourceText:NLLevelName",
        0x13150: "80=resolved 98=formattedAddress s48=resolvedHost:NLString64 s144=socketAddress",
        0x13260: "bb=resolved s48=candidate:NLNetworkAddress",
        0x13360: "s48=name",
        0x1E560: "7d=managerStorage af=streamingManager b6=pendingCount bd=pendingCapacity s280=backoff",
        0x1E7D0: "5b=lockWasHeld s88=backoff",
        0x1EEE0: "47=wasLocked 67=worldManager 91=spawnManager bb=dynamicManager s64=lock s80=backoff",
        0x20E60: "10=worldManager 22=spawnManager 36=dynamicManager",
        0x2CB80: "9f=frameIndex ab=clearedIndex af=frameOffset",
        0x1EE00: "77=worldManager s80=backoff",
        0x1F020: "88=remainingBytes 109=managerList 10d=managerIt 113=managerEnd 12c=manager 135=managerID 141=managerBit 14f=maskOffset 19f=managerBaseFrame 2c0=stateManagerID s136=backoff",
        0x1F510: "9a=applied b9=remainingBytes 12d=previousManagerID 149=baselineIndex 1b1=managerIt 1b7=managerEnd 1dc=managerID 689=readyManagerID s120=baselineCount s176=backoff",
        0x205E0: "3c=frameStash 5b=stashEnd 68=stashEntry 85=stashEntries s32=lookupResult s72=requestedFrame",
        0x21320: "2e=lookupEntity 4e=objectOwner 5a=managerOffset 6c=objectManager 7f=entityIndex 88=generation 8d=generationOffset 9f=entitySlotOffset b8=ownerOffset c0=ownerManager c9=entity:NLEntity* d1=component d8=componentsEnd ec=componentNetworkID 112=predictionCount 119=predictedIndex 120=predictionData 12b=foundPrediction 153=nextIndex s56=lookupID",
        0x44B70: "47=readyMessage",
        0x44BE0: "47=initialFrameReadyMessage",
        0x44C50: "46=ackMessage",
        0x47200: "2e=transport 3c=dataLength 5b=canSend 84=emptyMessage d1=channelAvailable f8.rdi=frameMessage 109=payloadSize 12b=allocatedBlock 131=payloadCopy",
    },
    RL: {
        0x1CFFA0: "18=previousReasons 23=updatedReasons 75=roleOffset 8e=flowUpdate bd=previousLock 100=visibilityJob s48=jobHandle s112=queueLock s120=requestedHidden s128=requestedReasons",
        0x2F1D0: "a=globalPinIndex",
        0x2F200: "24=pinIndex 4a=threadInitEpoch ac=pinName b0=nameOffset c4=requestedChar c9=charDifference",
        0x1341F0: "a=entityIndex",
        0x1D0BA0: "d=componentTypeIDs 14=typesEnd 18=typeIt",
        0x1515A0: "1=state:NLStateStorage* 19=statesEnd:NLStateStorage*",
        0x197EE0: "76=memoryFileError 8e=namedFileError s40=readError",
        0x1980A0: "60=newPosition 98=memoryFileError ab=namedFileError s40=seekError",
        0x1D0FB0: "48=listenerIndex 5c=listenerOffset 92=component 99=componentsEnd s48=changedID",
        0x1D6710: "41=endIndex 83=foundIndex 95=entries a1=entry s32=searchResult",
        0x1DBE50: "e=effectiveAlignment",
    },
    PHYS: {
        0x5D80: "73=hitReport:NLControllerCallback* 97=behaviorCallback:NLControllerCallback*",
        0x5F10: "13=unlockScene:NLPhysicsScene* 23=initialPosition 3a=ownerRole 44=lockScene:NLPhysicsScene* 7b=primaryRole 85=primaryScene:NLPhysicsScene* b8=secondaryRole c2=secondaryScene:NLPhysicsScene* f6=unlockRole",
        0x6130: "63=physicsLayer 9d=capsule:NLPxController* cd=networkRole fd=threadID 123=allocation 129=controllerUserData 18e=actorUserData 1a9=spawnPosition 1b6=actor 249=centerZ 263=halfAngleSine 294=capsuleActor s64=actorPose:NLPxPose s96=footPosition:NLPxExtendedVec3",
        0x7B00: "41=footZ 59=footY 79=footX s32=zSample:NLPxExtendedVec3 s56=ySample:NLPxExtendedVec3 s80=xSample:NLPxExtendedVec3",
        0x52150: "7e=physicsScene 81=rotationW 86=rotationZ 8c=rotationY c5=deltaX d7=deltaY e3=deltaZ 103=lengthSquared 107=fraction 11b=sweepLength 19b=hitFlags 1bc=filterBits 30b=hasBlock 39f=inverseLength 417=contactX 41d=contactY 423=contactZ 429=normalX 42f=normalY 435=normalZ 43b=hitDistance 458=hitActor 480=hitShape s120=direction:NLVec3 s160=startPose:NLPxPose s208=blockingHit:NLPxSweepHit s272=hasBlockingHit s616=rotationX",
        0x546C0: "a8=rotationW d0=fromXY 118=toXY 161=didHit s88=toCenter:NLVec3 s104=fromCenter:NLVec3 s120=capsule:NLPxCapsule s136=uprightRotation",
        0x86510: "14=listener 18=bodySlot 65=actor 6c=actorPose ae=position b3=rotation c7=clampedPosition 124=currentTransforms 128=previousTransforms",
        0x86940: "26=bodySlot 43=actor 4a=globalPose 90=rotation 9d=clampedPosition ae=previousTransforms c1=currentTransforms d3=listener s80=bodyPose:NLTransform",
        0x86A90: "22=bodyToLocalRotation 26=bodyToLocalPosition 2a=bodyWorld:NLTransform* s32=bodyPose:NLTransform",
        0x545E0: "s64=queryFilter:NLPhysicsQueryFilter s96=queryResult:NLPhysicsQueryHit",
        0x54660: "s64=queryFilter:NLPhysicsQueryFilter",
        0x88640: "17=bodySlot 27=bodies 35=worldPosition 3e=actor 42=dynamicActor bb=transformOffset bf=currentTransforms s32=bodyFlags s48=worldRotation s64=actorPose",
        0x88770: "13=bodySlot 2f=actor 33=dynamicActor 41=globalPose s32=pivotPose s64=actorPose",
        0x8590: "4=layer",
    },
    AI: {
        0x9B530: "s32=emptyJobHandle",
        0x9B570: "48=prePhysicsJob s32=jobHandle:NLJobHandle s48=jobCounter:NLJobHandle",
        0x9B740: "55=firstJob 82=firstParent cb=secondJob f8=secondParent 141=lastJob s32=jobHandle:NLJobHandle s48=jobArguments s64=counterStorage",
    },
}


# Names for recovered behavior where the complete native prototype is still unknown.
FUNCTION_NAMES = {
    EXE: {
        0x069B60: "Evade_registerFlowPins",
        0x06B950: "Evade_getDirection",
        0x06BD20: "Evade_enterGroundEvade",
        0x06C460: "Evade_updateGroundEvade",
        0x06CF80: "Evade_computeActiveSteering",
        0x080440: "Shield_updateHeldBodyVelocity",
        0x081330: "Shield_computeHeldBodyTarget",
        0x0818B0: "Shield_gatherRocks",
        0x097030: "Launch_resolveRigidBody",
        0x0A2840: "Jump_setupStateMachine",
        0x0A2AE0: "Jump_onPressed",
        0x0A8D60: "Launch_prepareInitialPickup",
        0x0AC400: "Launch_searchCandidates",
        0x0AD5C0: "Launch_queryCameraTarget",
        0x0AF960: "Launch_updateTargetSelection",
        0x0BC750: "Launch_beginPickupMotion",
        0x0C2BB0: "Launch_updateObjectWithCamera",
        0x0C3930: "Launch_getReleaseTarget",
        0x0C3C60: "Launch_solveCameraTarget",
        0x0C4ED0: "Launch_refreshHeldTarget",
        0x0C6010: "Launch_bindHeldRigidBody",
        0x0CF7F0: "Melee_onPressed",
        0x0CF970: "Melee_enterAttack",
        0x0D1130: "Melee_publishAnimatedTarget",
        0x0E4080: "Slam_submitImpact",
        0x13DDE0: "GameEvent_executeClientVisualAction",
        0x176F90: "Explosion_initRequest",
        0x31D6C0: "WeaponAnimationInput_registerFlowPins",
        0x31E730: "WeaponAnimationInput_onShot",
        0x31E910: "WeaponAnimationInput_requestWeaponDrop",
        0x31EAE0: "WeaponAnimationInput_onEquippedIDChanged",
        0x31EB20: "WeaponAnimationInput_resolveParameterIndices",
        0x31ECD0: "WeaponAnimationInput_cacheEquippedWeapon",
        0x3BA170: "GameWeapon_updateForRole",
        0x414900: "Explosion_shouldIgnoreRecipient",
        0x415540: "Explosion_applyToRecipient",
        0x417D80: "Explosion_processSphereRecipients",
        0x5F1140: "WorldLoader_waitForEpisodeLayers",
    },
    PHYS: {0x051260: "PhysicsScene_sweepClosestInternal"},
    PUPPET: {0x028E90: "MatchNode_buildMotionGoal"},
}

COMMENTS = {
    EXE: {
        0x06BD20: "Ground Evade writes action 800 with its initial target and duration.",
        0x06CA36: "Active Evade republishes the animated target; it does not choose the initial aim direction again.",
        0x06CF80: "During the steering window, live camera axes shape wanted movement. Zero movement gives zero steering.",
        0x083530: "Native gather changes bodies only on authority; the present heldObjects list can contain rocks from the other player's pool.",
        0x09BA3E: "Melee/Evade cross-cancel uses current activity and the other edge's previous-state latch.",
        0x0AFCCC: "While idle, publish the winning rigid-body hint to the primary Launch object without beginning a hold.",
        0x0A8E24: "Ordinary pickup starts upward from the prop's center of mass.",
        0x0C028B: "The native nonzero velocity request identifies an actual Launch release for this body.",
        0x0C3AA9: "Without an explicit target, stock non-primary casters fall back to a player-tagged target.",
        0x0C4C4F: "Immediate refresh can fall back to the release target again; the held-update caller disables this recursion path.",
        0x0D042F: "Melee submits the blast here. Ground query and authored impact effects are separate.",
        0x0E4353: "Slam submits its explosion directly to the shared queue.",
        0x13E5ED: "Authored melee point light; this handler looks up global intensity on authority even when executing locally.",
        0x1413C0: "Dropped weapon state gates the bone-attached particle/light dispatch.",
        0x177418: "The shared explosion queue receives the source's native instance handle in request+4.",
        0x31E741: "Authority sets the shot latch and restarts the recoil clock; client presentation consumes its own latch.",
        0x31EAB4: "On death, request dropped state (+826) and mark it pending (+827). The weapon update applies it.",
        0x31EEB7: "The equipped ID is cached even if the item is not yet resolved; refresh after the replica exists.",
        0x31F123: "Pass native time since the last shot to the animation graph.",
        0x34CAF4: "Native player-wide health/death event; HUD fade and per-entity messages are separate.",
        0x3A5DD0: "Combat audio may reach the dialogue update while the episode has no dialogue manager.",
        0x3B817E: "Enable item-bone updates only while the weapon is held.",
        0x3BA1E8: "Replica reapplies the replicated current dropped state, then clears its pending flag.",
        0x3BA36F: "Authority consumes requestedDrop and dropPending. LAN respawn requests the inverse of the native death transition.",
        0x414900: "Self exclusion compares role-specific entity/package pointers, so a replica source cannot match its authority counterpart.",
        0x417E25: "SphereCheck enumerates candidate bodies; the later recipient path can apply the blast.",
        0x502B1E: "Layer data ready bits: quest = 1, entities = 2, scripts = 4. State 2 requires 3 or 7.",
        0x502DE7: "Presentation layer state 3 also waits for authority streaming readiness.",
        0x543BFB: "Native firing LOS can return a blocker even without an entity handle.",
        0x5A9120: "Check weapon-block and no-target behavior before roster classification.",
        0x5F1140: "Same-map Executive reload can stall here in progress 3; the missing layer file-ready bits remain unexplained.",
    },
    CORE: {
        0x0F9450: "Streaming fills the animation source's clip vector at instance+208.",
        0x0F9700: "The play-time callback needs its clip to be loaded, as does the animation-index callback at 0F9760.",
        0x156BB0: "Movement smoothing comes from the model's tuning input at +336; restore of the system can leave it stale.",
        0x158EB0: "Animated locomotion uses animation displacement, including the early root motion in Melee/Evade overlap.",
        0x1AD9A0: "Role 2 selects the server scene; this SphereCheck only enumerates rigid handles.",
    },
    PHYS: {
        0x052150: "Launch lift prediction uses this native closest sweep with penetration normals.",
        0x055BD0: "Read-only overlap returning rigid-body handles; the melee preview does not call the blast recipient path.",
        0x088770: "The package pivot can return a pending kinematic target instead of the SDK actor's raw pose.",
    },
    PUPPET: {
        0x0168D0: "Possession can change prediction state without refreshing this ControlParameters writer flag.",
        0x028E90: "Constructs a motion goal in actor space for the MatchNode's motion-tree query.",
        0x0294A0: "Entry queries the motion tree and starts at the selected clip time. The tested wavedash gain came from starting one clip frame deeper.",
        0x029AE0: "Sample the selected clip trajectory and correct its motion toward the target.",
        0x02A30D: "Replica curve lookup indexes the clip table with the decoded signed selector. A zero payload decodes to -1.",
        0x02DF50: "Mixer copies inputs during pre-physics pruning; the queued post-physics camera filter does not copy them again.",
        0x040030: "Nearest-key selection is used by the directional Evade start graph (right, forward, left).",
    },
    INPUT: {
        0x5540: "Retail demo recording transfers two gamepad blocks; this is separate from network input history.",
        0x62A0: "Direct keyboard bindings distinguish held actions and presses using the current and previous virtual-key snapshots.",
        0x0A380: "InputX86 polls gameplay mouse buttons with GetAsyncKeyState. A posted window mouse message need not fire a weapon.",
    },
}


FINDINGS_LAYOUTS = {
    EXE: {
        "NLExplosionRequest", "NLExplosionSystem", "NLGameWeapon", "NLGameWeaponState",
        "NLLaunchAbility", "NLLaunchObject", "NLReticleInputs", "NLShieldAbility",
        "NLShieldObject", "NLShieldRock", "NLStreamingLayer", "NLStreamingLayerData",
        "NLTargetSelector", "NLWeaponAnimationInput",
    },
    CORE: {"NLSphereCheck"},
    INPUT: {"NLInputX86"},
}

FINDINGS_LAYOUT_CHECKS = {
    "NLExplosionRequest": {"sourceHandle": 4, "origin": 68, "radius": 88},
    "NLExplosionSystem": {"requests": 232, "count": 240, "capacity": 244},
    "NLGameWeapon": {"state": 8},
    "NLGameWeaponState": {"dropped": 825, "requestedDrop": 826, "dropPending": 827},
    "NLStreamingLayer": {"role": 144, "data": 152, "state": 160},
    "NLStreamingLayerData": {"fileReadyBits": 32},
    "NLSphereCheck": {"center": 8, "radius": 20},
    "NLInputX86": {"currentKeys": 10, "previousKeys": 526},
    "NLWeaponAnimationInput": {
        "controlParameters": 80, "aim": 208, "equippedID": 352, "serverShot": 400,
        "clientShot": 401, "shotAge": 404, "cachedEquippedID": 408, "weaponSwitched": 425,
    },
}

FINDINGS_LOCALS = {
    EXE: {
        0x0CFEB0: "s744=blastRequest",
        0x1413C0: "3ed=resolvedWeapon 3f2=equippedWeapon",
        0x31E910: "5e=weaponEntity s64=roleWeaponID",
        0x31ECD0: "199=weaponComponent s64=roleWeaponID",
        0x31EEE0: "50=parameters 7e=ownerBits 216=shotThisFrame",
        0x3B80A0: "23=collision c7=boneUpdater",
        0x3BA210: "f5=dropState",
        0x3D5DA0: "60=queueTail",
        0x5029C0: "158=layerData",
    },
    PHYS: {0x055BD0: "s216=hitCount 127=overlapScene"},
    PUPPET: {0x0294A0: "39=matchedClipTime"},
}


def signatures(module, findings_only=False):
    results = {}
    baseline = "" if findings_only else SIGNATURES.get(module, "")
    for line in (baseline + FINDINGS_SIGNATURES.get(module, "")).strip().splitlines():
        if not line:
            continue
        addr, result, name, args = re.fullmatch(r"(\w+)\s+(.+?)\s+(\w+)\((.*)\)", line).groups()
        results[int(addr, 16)] = (result, name, args)
    return results


def layout_definitions(header):
    return re.findall(r"struct\s+((?:__declspec\(align\(\d+\)\)\s+)?)(NL\w+)\s*(\{[^{}]*\})\s*;",
                      header + ANALYSIS_TYPES)


def set_name(ea, name):
    # Leave existing exports, analyst names and shared implementations intact.
    current = ida_name.get_ea_name(ea)
    func = ida_funcs.get_func(ea)
    derived_thunk_name = False
    if current.startswith("j_") and func and func.start_ea == ea and func.flags & ida_funcs.FUNC_THUNK:
        target, _ = ida_funcs.calc_thunk_func_target(func)
        derived_thunk_name = current == "j_" + ida_name.get_ea_name(target)
    if derived_thunk_name or not ida_bytes.has_user_name(ida_bytes.get_flags(ea)):
        if not ida_name.set_name(ea, name, ida_name.SN_CHECK):
            raise RuntimeError(f"Couldn't name {ea:#x} {name}")


def set_type(ea, declaration):
    if not idc.SetType(ea, declaration + ";"):
        raise RuntimeError(f"Couldn't type {ea:#x}: {declaration}")


def parse_type(declaration):
    tif = ida_typeinf.tinfo_t()
    if not ida_typeinf.parse_decl(tif, None, declaration + ";", ida_typeinf.PT_SIL):
        raise RuntimeError(f"Couldn't parse {declaration}")
    return tif


def local_labels(labels):
    for label in labels.split():
        location, annotation = label.split("=")
        name, _, typ = annotation.partition(":")
        yield location, name, typ


def annotate_locals(ea, labels):
    function = ida_hexrays.decompile(ea)
    if not function:
        raise RuntimeError(f"No pseudocode for {ea:#x}")
    function.get_pseudocode()
    saved = ida_hexrays.lvar_uservec_t()
    ida_hexrays.restore_user_lvar_settings(saved, ea)
    by_location = {}
    for local in function.lvars:
        if local.name and not local.is_arg_var:
            location = f"s{local.get_stkoff()}" if local.is_stk_var() else f"{local.defea - ea:x}"
            by_location.setdefault(location, []).append(local)
            if local.is_reg_var():
                register = ida_hexrays.print_vdloc(local.location, local.width)
                by_location.setdefault(f"{location}.{register}", []).append(local)
    for location, name, typ in local_labels(labels):
        # A previously applied aggregate can absorb several stack temporaries.
        info = ida_hexrays.lvar_saved_info_t()
        existing = next((entry for entry in saved.lvvec if entry.name == name), None)
        if existing:
            if not typ or existing.type.equals_to(parse_type(f"{typ} item")):
                continue
            info.ll = existing.ll
        else:
            candidates = by_location.get(location, [])
            if len(candidates) != 1:
                raise RuntimeError(f"{ea:#x}+{location}: cannot uniquely identify {name}")
            local = candidates[0]
            if local.has_user_name and local.name != name:
                raise RuntimeError(f"{ea:#x}+{location}: existing local {local.name} conflicts with {name}")
            info.ll = local
        info.name = name
        flags = ida_hexrays.MLI_NAME
        if typ:
            info.type = parse_type(f"{typ} item")
            flags |= ida_hexrays.MLI_TYPE
        if not ida_hexrays.modify_user_lvar_info(ea, flags, info):
            raise RuntimeError(f"Couldn't annotate {name} at {ea:#x}")


def symbol_declarations(module, findings_only=False):
    imports = {} if findings_only else IMPORTS.get(module, {})
    for rva, (dll, target) in (imports | FINDINGS_IMPORTS.get(module, {})).items():
        result, _, args = signatures(dll)[target]
        yield rva, None, f"{result} (__fastcall *slot)({args})"
    if not findings_only:
        for rva, (name, typ) in GLOBALS.get(module, {}).items():
            yield rva, name, f"{typ} value"
        for rva, declaration in {EXE: EXE_SLOTS, PHYS: PHYS_SLOTS}.get(module, {}).items():
            yield rva, None, declaration
    for rva, (result, name, args) in signatures(module, findings_only).items():
        # Optimized internal helpers can omit an argument register entirely.
        convention = "__usercall" if "@<" in args else "__fastcall"
        retloc = "@<rax>" if convention == "__usercall" and result != "void" else ""
        yield rva, name, f"{result} {convention} function{retloc}({args})"


def virtual_call(ea, owner, member):
    methods = ida_typeinf.tinfo_t()
    if not methods.get_named_type(None, owner):
        raise RuntimeError(f"Missing virtual method table {owner}")
    _, field = methods.get_udm(member)
    insn = ida_ua.insn_t()
    if (not field or not field.type.is_funcptr() or not ida_ua.decode_insn(insn, ea) or
            idc.print_insn_mnem(ea) != "call" or insn.ops[0].addr != field.offset // 8):
        raise RuntimeError(f"{ea:#x}: expected call to {owner}::{member}")
    return insn, methods.get_tid(), field.type.get_pointed_object()


def annotate(module, findings_only=False):
    if findings_only or module not in SIGNATURES:
        header = (MULTIPLAYER / "NorthlightTypes.h").read_text()
        selected = FINDINGS_LAYOUTS.get(module, set())
        declarations = "\n".join(f"struct {alignment}{name} {body};"
                                 for alignment, name, body in layout_definitions(header)
                                 if name in selected)
    else:
        source = (MULTIPLAYER / "NorthlightTypes.h").read_text().split("static_assert", 1)[0]
        declarations = "\n".join(line for line in source.splitlines() if not line.startswith("#"))
        declarations += ANALYSIS_TYPES
    if declarations and idc.parse_decls(declarations, idc.PT_SIL):
        raise RuntimeError("Could not import the native layouts")
    base = ida_nalt.get_imagebase()
    names = FUNCTION_NAMES.get(module, {})
    for rva in signatures(module, findings_only).keys() | names.keys():
        ea = base + rva
        func = ida_funcs.get_func(ea)
        if not func or func.start_ea != ea:
            raise RuntimeError(f"{module}+{rva:x} is not a function entry")
    for rva, name, decl in symbol_declarations(module, findings_only):
        if name:
            set_name(base + rva, name)
        set_type(base + rva, decl)
    for rva, name in names.items():
        set_name(base + rva, name)
    for rva, comment in COMMENTS.get(module, {}).items():
        ea = base + rva
        previous = ida_bytes.get_cmt(ea, True) or ""
        if comment not in previous.splitlines():
            if not ida_bytes.set_cmt(ea, "\n".join(filter(None, (previous, comment))), True):
                raise RuntimeError(f"Couldn't comment {module}+{rva:x}")
    if not findings_only:
        for rva, method in CALL_OPERANDS.get(module, {}).items():
            insn, tid, _ = virtual_call(base + rva, *method)
            if not ida_bytes.op_stroff(insn, 0, [tid], 0):
                raise RuntimeError(f"Couldn't type indirect call {module}+{rva:x}")
    locals_for_module = {} if findings_only else LOCALS.get(module, {})
    for rva, labels in (locals_for_module | FINDINGS_LOCALS.get(module, {})).items():
        annotate_locals(base + rva, labels)


def argument_names(tif):
    if tif.is_funcptr():
        tif = tif.get_pointed_object()
    details = ida_typeinf.func_type_data_t()
    return [arg.name for arg in details] if tif.get_func_details(details) else []


def symbol_names(module, findings_only=False):
    base = ida_nalt.get_imagebase()
    addresses = {rva for rva, _, _ in symbol_declarations(module, findings_only)}
    addresses.update(FUNCTION_NAMES.get(module, {}))
    return {rva: ida_name.get_ea_name(base + rva) for rva in addresses}


def export_names(module):
    if module not in EXPORT_DIRECTORIES:
        return {}
    base = ida_nalt.get_imagebase()
    directory = base + EXPORT_DIRECTORIES[module]
    count = ida_bytes.get_dword(directory + 24)
    functions, names, ordinals = (base + ida_bytes.get_dword(directory + i) for i in (28, 32, 36))
    targets = signatures(module)
    result = {}
    for i in range(count):
        index = ida_bytes.get_word(ordinals + 2 * i)
        rva = ida_bytes.get_dword(functions + 4 * index)
        if rva in targets:
            text = base + ida_bytes.get_dword(names + 4 * i)
            name = ida_bytes.get_strlit_contents(text, -1, ida_nalt.STRTYPE_C).decode("ascii")
            result.setdefault(rva, set()).add(name)
    return result


def verify(module, findings_only=False):
    base = ida_nalt.get_imagebase()
    for rva, name in FUNCTION_NAMES.get(module, {}).items():
        ea = base + rva
        if not ida_bytes.has_user_name(ida_bytes.get_flags(ea)):
            raise RuntimeError(f"{module}+{rva:x}: missing symbol {name}")
    for rva, comment in COMMENTS.get(module, {}).items():
        if comment not in (ida_bytes.get_cmt(base + rva, True) or "").splitlines():
            raise RuntimeError(f"{module}+{rva:x}: missing comment")
    named_count = len(FUNCTION_NAMES.get(module, {}))
    comment_count = len(COMMENTS.get(module, {}))
    exports = export_names(module)
    entries = {name for _, _, _, name in idautils.Entries()} if exports else set()
    for rva, name, decl in symbol_declarations(module, findings_only):
        ea = base + rva
        actual = ida_typeinf.tinfo_t()
        expected = parse_type(decl)
        if (not ida_nalt.get_tinfo(actual, ea) or not actual.equals_to(expected) or
                argument_names(actual) != argument_names(expected)):
            raise RuntimeError(f"{module}+{rva:x}: expected {expected}, found {actual}")
        if name:
            allowed = exports.get(rva, {name, EXISTING_NAMES.get(module, {}).get(rva)})
            current = ida_name.get_ea_name(ea)
            if not current or current not in allowed:
                raise RuntimeError(f"{module}+{rva:x}: unexpected symbol {current} (expected {name} or its retail/analyst name)")
            if rva in exports and not exports[rva] <= entries:
                raise RuntimeError(f"{module}+{rva:x}: missing retail export {exports[rva] - entries}")
    if not findings_only:
        for rva, method in CALL_OPERANDS.get(module, {}).items():
            _, tid, _ = virtual_call(base + rva, *method)
            if ida_bytes.get_stroff_path(base + rva, 0) != ([tid], 0):
                raise RuntimeError(f"{module}+{rva:x}: missing virtual call operand")

    header = (MULTIPLAYER / "NorthlightTypes.h").read_text()
    definitions = layout_definitions(header)
    if findings_only or module not in SIGNATURES:
        definitions = [definition for definition in definitions
                       if definition[1] in FINDINGS_LAYOUTS.get(module, set())]
    layouts = {}
    for alignment, name, body in definitions:
        layout = ida_typeinf.tinfo_t()
        members = ida_typeinf.udt_type_data_t()
        if not layout.get_named_type(None, name) or not layout.get_udt_details(members):
            raise RuntimeError(f"Missing layout: {name}")
        expected = parse_type(f"struct {alignment}ExpectedLayout {body}")
        fields = ida_typeinf.udt_type_data_t()
        if not expected.get_udt_details(fields) or len(members) != len(fields) or layout.get_size() != expected.get_size():
            raise RuntimeError(f"Layout differs: {name}")
        for member, field in zip(members, fields):
            if member.name != field.name or member.offset != field.offset or not member.type.equals_to(field.type):
                raise RuntimeError(f"Layout differs: {name}::{field.name}")
        layouts[name] = layout
    for struct, owner, member, expected in re.findall(
            r"(?:sizeof\((\w+)\)|offsetof\((\w+),\s*(\w+)\))\s*==\s*(0x[0-9a-fA-F]+|\d+)", header):
        if (struct or owner) not in layouts:
            continue
        if struct:
            actual = layouts[struct].get_size()
        else:
            _, field = layouts[owner].get_udm(member)
            actual = field.offset // 8 if field else None
        if actual != int(expected, 0):
            raise RuntimeError(f"{struct or owner} {member}: expected {expected}, found {actual}")
    for owner, checks in FINDINGS_LAYOUT_CHECKS.items():
        if owner in layouts:
            for member, expected in checks.items():
                _, field = layouts[owner].get_udm(member)
                if not field or field.offset // 8 != expected:
                    raise RuntimeError(f"{owner}::{member}: expected offset {expected}")

    locals_count = 0
    locals_for_module = {} if findings_only else LOCALS.get(module, {})
    for rva, labels in (locals_for_module | FINDINGS_LOCALS.get(module, {})).items():
        saved = ida_hexrays.lvar_uservec_t()
        ida_hexrays.restore_user_lvar_settings(saved, base + rva)
        for _, name, typ in local_labels(labels):
            local = next((entry for entry in saved.lvvec if entry.name == name), None)
            if not local or (typ and not local.type.equals_to(parse_type(f"{typ} item"))):
                raise RuntimeError(f"{module}+{rva:x}: missing or mistyped local {name}")
            locals_count += 1
    return (f"{len(signatures(module, findings_only))} function prototypes, {named_count} additional function names, "
            f"{locals_count} locals, {len(layouts)} layouts, {comment_count} comments")


@contextmanager
def database(module, write=False):
    path = (DUMP / (module + ".i64")).resolve(strict=True)
    if path.parent != DUMP or idapro.open_database(str(path), False):
        raise RuntimeError(f"Cannot open {path}")
    save = False
    try:
        if Path(ida_loader.get_path(ida_loader.PATH_TYPE_IDB)).resolve() != path:
            raise RuntimeError("Unexpected active database")
        if ida_nalt.retrieve_input_file_md5().hex() != INPUT_MD5[module]:
            raise RuntimeError("Input fingerprint differs from the supported DX11 build")
        yield
        save = write
    finally:
        idapro.close_database(save)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("module", choices=INPUT_MD5)
    parser.add_argument("--findings", action="store_true", help="apply only recent findings to an annotated database")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--apply", action="store_true", help="save, reopen and verify the database")
    mode.add_argument("--verify", action="store_true", help="check the saved annotations without editing")
    args = parser.parse_args()
    with database(args.module, args.apply):
        if not args.verify:
            annotate(args.module, args.findings)
        summary = verify(args.module, args.findings)
        if args.apply:
            saved_names = symbol_names(args.module, args.findings)
    if args.apply:
        with database(args.module):
            summary = verify(args.module, args.findings)
            if symbol_names(args.module, args.findings) != saved_names:
                raise RuntimeError("Function, global or import names changed after reopening")
    status = "saved and reopened" if args.apply else "verified" if args.verify else "dry run"
    print(f"{args.module}.i64: {summary}; {status}")


if __name__ == "__main__":
    main()
