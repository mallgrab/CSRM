#include "MultiplayerInternal.h"
#include "PropMotion.h"
#include "Hacks.h"
#include <math.h>
#include <string.h>

namespace lan {

constexpr size_t variableUpdateAction = 0x11902B0;

std::atomic<const Destination*> serverTravel{nullptr};
const Destination* pausedTravel;
std::atomic_bool loadingLanWorld{false};
GameplayFrame serverGameplay, clientGameplay;
SRWLOCK frameLock = SRWLOCK_INIT;
bool receivedGameplay;
ULONGLONG receivedAt;

static void collectGameplay(float deltaTime)
{
    GameplayFrame frame{};
    frame.version = gameplayVersion;
    frame.replayReply = inputReplayReply();
    frame.meleeLightIntensity = collectMeleeLightIntensity();

    NLServerSession* session = at<NLSessionManager*>(sessionManagerPtr)->server->session;
    updateModeRound(session, frame.score, deltaTime);
    collectEnemies(frame, session);

    NLPlayerStatus* campaignStatus = nullptr;
    NLGameInventory* campaignInventory = nullptr;

    for (int slot = 0; slot < playerLimit; slot++) {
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
            // Story updates the combat return mode but leaves the action return mode unchanged.
            const int mode = campaignStatus->returnMode;
            if ((mode == 1 || mode == 2 || mode == 4) && status->returnMode != mode)
                callStateMethod(0x4CE7C0, status, mode);

            if (status->overrideMode != campaignStatus->overrideMode)
                callStateMethod(0x4CE990, status, campaignStatus->overrideMode, campaignStatus->overrideMode >= 0);
        }

        NLGameServerController* controller = (NLGameServerController*)serverController(session, slot);
        NLTransformComponent* transform = entityTransform(avatar);
        Byte* logic = (Byte*)componentWithTable(avatar, image + 0xCFB7A8);
        NLCharacterControllerState* state = (NLCharacterControllerState*)componentWithTable(avatar, coreImage + 0x5AEA18);
        if (logic && controller && transform) {
            predictions::WorldAbilityMotion& motion = frame.abilityMotion[slot];
            motion.input = controller->input.inputIndex;
            motion.teleport = transform->teleportSequence;
            const NLComponent* weapon = componentWithTable(avatar, image + 0xD4E2F0);
            motion.weaponShotAge = weapon && weapon->instance ? *(const float*)((const Byte*)weapon->instance + 404) : 10.0f;
            motion.unlocks = 0x80;
            for (unsigned i = 0; i < 7; i++)
                motion.unlocks |= (logic[1116 + 12*i] != 0) << i;
            motion.shield = **(const Byte**)(logic + 352);
            motion.compelling = **(const Byte**)(logic + 608);
            const Byte* movement = (Byte*)componentWithTable(avatar, image + 0xD66B80);
            if (movement) {
                motion.dead = movement[276];
                motion.hit = movement[432] && state;
                if (motion.hit) {
                    memcpy(&motion.hitTarget, movement + 928, sizeof(motion.hitTarget));
                    memcpy(motion.hitMotion, &state->requestedMovement, sizeof(motion.hitMotion));
                }
            }
            const Byte* launch = (Byte*)componentWithTable(avatar, image + 0xCFE830);
            motion.launchStrafe = launch && launch[1240];
            if (slot == 1) {
                const NLComponent* animation = componentWithTable(avatar, image + 0xD4BEA0);
                if (animation && animation->instance) {
                    const Byte* input = (const Byte*)animation->instance;
                    motion.launchActive = **(const bool* const*)(input + 192);
                    motion.launchStage = **(const int* const*)(input + 224);
                    memcpy(motion.launchTarget, *(const float* const*)(input + 240), sizeof(motion.launchTarget));
                    motion.launchEndReason = **(const int* const*)(input + 256);
                }
            }
            const Byte* compel = (Byte*)componentWithTable(avatar, image + 0xCEFA20);
            if (compel && *(const uint32_t*)(compel + 368)) {
                // The native idle target search already checked health, range,
                // cone and line of sight. Share that choice before the press.
                NLEntity* target = serverEntity(*(const uint32_t*)(compel + 368));
                NLTransformComponent* root = target ? entityTransform(target) : nullptr;
                if (root) {
                    motion.hasCompelTarget = 1;
                    memcpy(motion.target, motion.compelling ? (const float*)(compel + 544) : root->world.position,
                           sizeof(motion.target));
                }
            }
        }
        PlayerRespawn& respawn = respawns[slot];

        updatePlayerRespawn(respawn, avatar, health, controller, transform, state, deltaTime);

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

        collectEquippedWeapon(frame.equipment[slot], inventory);

        if (slot == 1)
            collectGuestHud(frame.guestHud, avatar, health, inventory);
    }
    collectShieldRocks(frame);

    AcquireSRWLockExclusive(&frameLock);
    const NLHUDHealth& previousHealth = serverGameplay.guestHud.health;
    frame.cameraMode = campaignStatus && (unsigned)campaignStatus->publishedMode <= 4 ?
        (uint8_t)(campaignStatus->publishedMode + 1) : 0;

    if (previousHealth.health != frame.guestHud.health.health)
        frame.guestHud.health.visibilityTimer = at<float>(0x1195A80);
    else
        frame.guestHud.health.visibilityTimer = fmaxf(0, previousHealth.visibilityTimer - deltaTime);

    serverGameplay = frame;
    ReleaseSRWLockExclusive(&frameLock);
}

void finishServerAIFrame(NLBonsaiManager* manager, float deltaTime)
{
    finishLanAIJobs(manager, deltaTime);

    if (at<NLCharacterManager*>(serverCharacters)) {
        collectGameplay(deltaTime);

        if (const Destination* const map = serverTravel.exchange(nullptr)) {
            NLServerSession* session = at<NLSessionManager*>(sessionManagerPtr)->server->session;

            if (session && serverPlayerCount(session) == playerLimit) {
                at<NLString* (*)(NLString*, const char*)>(0xCE0320)(&session->episode.string, map->jumpPoint);
                loadSector(serverLoadEpisode, session, map);
            }
        }
    }
}

void resetGameplayForMenu()
{
    resetEquipment();
    clearPropOrder();
    clearLevelReplay();
    resumeLanAnimationPrediction(nullptr);
    followedAvatar = 0;
    predictions::detach();
    serverTravel = nullptr;
    pausedTravel = nullptr;
}

void bindPresentationPins()
{
    bindAnimationPins();
    bindHudDeathPin();
}

void handleInGameAction(NLInGameState* inGame, const uint32_t* action)
{
    if (*action == at<uint32_t>(variableUpdateAction) && followedAvatar) {
        float deltaTime = *(float*)(*at<Byte**>(clientTimeSlot) + 72);
        if (const NLCharacterInputFrame* frame = replayInput())
            showReplayView(*frame);
        predictions::render(inGame, action, (InGameAction)(image + inGameAction),
                            at<NLPlayerCameraRig*>(playerCameraState), deltaTime);
    } else {
        callStateMethod(inGameAction, inGame, action);
    }
    keepLanLoadoutResponsive(inGame);
}

void updateLanInGame(NLInGameState* inGame, float deltaTime)
{
    lobby::updateWindowTitle(inGame->state.client);

    if (pausedTravel) {
        const Destination* map = pausedTravel;
        pausedTravel = nullptr;

        loadSector(clientLoadEpisode, inGame->state.client->session, map);
        return;
    }

    if (const Destination* map = lobby::takeTravelRequest())
        serverTravel = map;

    callStateMethod(inGameTick, inGame, deltaTime);
    showReplayHud(inGame->hud);

    GameplayFrame frame;

    AcquireSRWLockShared(&frameLock);
    bool received = receivedGameplay && GetTickCount64() - receivedAt < 500;
    frame = clientGameplay;
    if (hosting) {
        frame.shieldRockCount = serverGameplay.shieldRockCount;
        memcpy(frame.shieldRocks, serverGameplay.shieldRocks, frame.shieldRockCount * sizeof(frame.shieldRocks[0]));
    }
    ReleaseSRWLockShared(&frameLock);

    int slot = lobby::localSlot();
    if ((received || hosting) && slot >= 0 && slot < playerLimit)
        applyShieldRocks(frame);
    if (received && slot >= 0 && slot < playerLimit) {
        if (!hosting) {
            receiveReplayReply(frame.replayReply);
            if (frame.healthEffect[slot] == dead)
                cancelLaunchPrediction();
        }
        updateHealthEffect(inGame->hud, frame.healthEffect[slot]);
        showRoundScore(inGame->hud, frame.score);
        applyEnemies(frame);
        applyEquippedWeapons(frame);
    } else {
        memset(displayRoots, 0, sizeof(displayRoots));
    }

    // Possession and the movement graph have a native lifetime independent
    // of our extra gameplay packet (including while that packet is late).
    NLClientSession* session = inGame->state.client->session;
    NLGameClientController* controller = session && session->parameters.kind > 1 ? (NLGameClientController*)session->controller : nullptr;
    NLEntity* avatar = controller ? avatarObject(&controller->base) : nullptr;
    if (avatar) {
        resumeLanAnimationPrediction(avatar);
        followLocalAvatar(avatar, controller);
    } else if (followedAvatar) {
        stopInputReplay();
        cancelLaunchPrediction();
        followedAvatar = 0;
        predictions::detach();
    }
}

}
