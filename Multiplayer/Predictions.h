#pragma once

#include <stddef.h>
#include <stdint.h>

struct NLEntity;
struct NLGameClientController;
struct NLInGameState;
struct NLPlayerCameraRig;

namespace predictions {
constexpr size_t restoreAndReplay = 0x433400;
constexpr size_t clientTimeSlot = 0xCE0CD8, playerCameraState = 0x1166F10;
constexpr size_t castFatRaySlot = 0xCDCE10;
constexpr size_t networkRoleSlot = 0xCE0CD0, isClientSlot = 0xCE0CE8;
constexpr size_t movementAnimationSetupSlot = 0xD4DD90, jumpUpdateBranch = 0xA2FF1;
constexpr size_t clientInputLengthBranch = 0x32D597;
constexpr unsigned char skipInputLength[] = {0x0F, 0x84, 0xB2, 0, 0, 0};
// The connected input callbacks require initialized native state machines,
// including Shield's idle input handler. Its world update stays on the server.
constexpr size_t abilitySetupRoles[] = {0x6B164, 0x7D648, 0xA2858, 0xCAA08, 0xCF5A4, 0xE388B};
constexpr size_t abilityStart = abilitySetupRoles[0];
constexpr size_t abilityBytes = abilitySetupRoles[sizeof(abilitySetupRoles) / sizeof(*abilitySetupRoles) - 1] + 4 - abilityStart;

constexpr unsigned maxReconciled = 14;
struct AnimatedTarget {
    float world[8]; // quaternion followed by position (two SIMD vectors)
    float time;
    int action;
};
struct WorldAbilityMotion {
    uint32_t input;
    float target[3];
    AnimatedTarget hitTarget;
    float hitMotion[8];
    uint8_t teleport, unlocks, shield, launchStrafe, compelling, hasCompelTarget, hit, dead;
    float launchTarget[3];
    int launchStage, launchEndReason;
    float weaponShotAge;
    uint8_t launchActive;
};
void receiveAbilities(const WorldAbilityMotion& state);
bool launchPickupAllowed();
bool sharedComponent(uint32_t contentType);
void connect(NLEntity* avatar, NLGameClientController* controller, unsigned char* game, unsigned char* core);
void detach();
unsigned excludeDelayed(uint8_t manager, uint32_t* ids);
// The startup installer validates the binary and makes these slots writable.
void installHooks(unsigned char* game, unsigned char* network, size_t reconcileSlot, size_t loadPredictedFrameSlot);
bool suppressLocomotionCameraBone();
void render(NLInGameState* state, const uint32_t* action, void (*update)(NLInGameState*, const uint32_t*),
            NLPlayerCameraRig* camera, float deltaTime);
}
