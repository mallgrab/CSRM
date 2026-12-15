#include "MultiplayerInternal.h"
#include <intrin.h>
#include <stdio.h>

namespace lan {

constexpr size_t connectPlayerCamera = 0x4B8170;
constexpr size_t activeCamera = 0x1166F18, playerCamera = 0x1166F28;
constexpr size_t serverPositions = 0x1115260;

uint64_t followedAvatar;
NLGameClientController* replayController;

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
                i++;

            bool added = i == sources.count && i < sources.capacity && i < 4;

            if (added)
                ids[sources.count++] = guestID;

            _InterlockedExchange8(&streaming->sourcesLock, 0);

            if (added)
                at<void (*)(void*)>(0xCDE5E0)(&streaming->networkStateVtable);
        }

        NLEntity* avatars[] = {host, guest};

        for (int slot = 0; slot < playerLimit; slot++) {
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

void followLocalAvatar(NLEntity* avatar, NLGameClientController* controller)
{
    replayController = controller;
    NLCharacterManager* characters = at<NLCharacterManager*>(clientCharacters);
    NLPlayerCameraRig* camera = at<NLPlayerCameraRig*>(playerCameraState);

    if (characters && camera && camera->tailCamera && camera->firstPersonCamera) {
        predictions::connect(avatar, controller, image, coreImage);
        const unsigned slot = avatar->globalID == (clientOwner | playerLayer::jesse) ? 0 : 1;
        AcquireSRWLockShared(&frameLock);
        predictions::WorldAbilityMotion motion = (hosting ? serverGameplay : clientGameplay).abilityMotion[slot];
        ReleaseSRWLockShared(&frameLock);
        if (validPosition(motion.launchTarget) && (!motion.hasCompelTarget || validPosition(motion.target)) &&
            (!motion.hit || (validRotation(motion.hitTarget.world) && validPosition(motion.hitTarget.world + 4) &&
                             isfinite(motion.hitTarget.time) && validRotation(motion.hitMotion) && validPosition(motion.hitMotion + 4))))
            predictions::receiveAbilities(motion);
        if (followedAvatar != avatar->globalID) {
            callStateMethod(registerCharacter, characters, avatar, 1);
            ((void (*)())(image + connectPlayerCamera))();
            followedAvatar = avatar->globalID;
        }
        static uint32_t lastTargetInput = UINT32_MAX;
        if (controller->input.inputIndex != lastTargetInput) {
            updateInputTarget(avatar, &controller->input);
            lastTargetInput = controller->input.inputIndex;
        }
    }
}

void enterInGame(NLInGameState* state)
{
    callStateMethod(inGameEnter, state);
    enterReplayWindow();

    if (loadingLanWorld) {
        finishClientPropLoad();
        NLClientSession* session = state->state.client->session;
        NLClientController* controller = nullptr;
        NLEntity* avatar = nullptr;

        if (session)
            controller = playerController(session);

        if (controller)
            avatar = avatarObject(controller);

        if (avatar) {
            followLocalAvatar(avatar, (NLGameClientController*)controller);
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
                  lobby::localSlot(), avatarStatus, id);

        logMessage(status);
        loadingLanWorld = false;
    }
}

}
