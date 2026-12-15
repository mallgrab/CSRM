#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>

#include "Predictions.h"
#include "Hacks.h"
#include "NorthlightTypes.h"
#include "PlayerLayer.h"
#include <malloc.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace predictions {
namespace {

using Byte = unsigned char;

Byte* image;
Byte* networkImage;

template<typename T>
T& at(size_t rva)
{
    return *(T*)(image + rva);
}

// Content IDs from the fingerprinted player layer. The same list selects the
// components to instantiate and the retail movement dependencies to connect.
const struct { uint32_t type; const char* name; } movementComponents[] = {
    {0xB2499390, "coregame::CharacterControllerComponent"}, {0xD8EEE5EF, "coregame::MovementModelComponent"},
    {0xBFAAB6C1, "MovementSystemComponent"}, {0xBFB5835E, "LocomotionProbeComponent"},
    {0x7FAA29D5, "AbilityJumpComponent"}, {0x682B350D, "MantleComponent"},
    {0x0B51526C, "GameAnimationInputMovementComponent"}, {0x3F623633, "GameAnimationInputAbilityComponent"},
    {0x5E7EA251, "GameAnimationInputWeaponComponent"},
    {0xBA766101, "AbilityLevitateComponent"}, {0x2794DA9A, "AbilityDodgeComponent"},
    {0x67D31989, "AbilitySprintComponent"}, {0x05C3CA15, "AbilitySlamComponent"},
    {0xEDFD8CC3, "AbilityMeleeComponent"}, {0xFAEEB13A, "AbilityForwardShieldComponent"},
    {0xFB50C69E, "FacingTargetComponent"}, {0x6FC7207C, "TargetSelectorComponent"},
    {0x069BC216, "AbilityResourceComponent"}, {0x1CF58B7E, "AbilityPropertiesComponent"},
    {0x900B9648, "FallComponent"}, {0xDFA54641, "GameCharacterCollisionsComponent"},
    {0x5DE9DAA6, "GameAnimationInputDamageComponent"}, {0x3E1053F2, "coregame::RagdollRecoveryComponent"}
};

// Resolved pin indices in r::FlowBlueprint, DX11 0.0.269.9979.
struct Connection {
    uint32_t sourceKind, sourceType, sourcePin;
    uint32_t targetKind, targetType, targetPin;
    uint32_t reserved[2];
};

struct Connections {
    NLVector names, resolved;
};

struct Blueprint {
    Byte reserved[360];
    NLVector inheritance;
    Connections common, client, server;
};

struct Node {
    const char* name;
    uint32_t type;
    Byte reserved[4];
    Byte* flow;
};

using FindPin = int (*)(const void*, const char*);
using Metadata = const Byte* (*)(const void*, unsigned);
using ConnectPin = bool (*)(void*, void*, bool);
using CRC = uint32_t (*)(const char*, uint32_t);
using GetNodes = void (*)(NLEntity*, NLComponent*, NLVector*, NLVector*);
using ConnectTable = void (*)(Blueprint*, const Connections*, const NLVector*, const NLVector*, bool);
using Lock = void (*)(Byte*, bool);
using Unlock = void (*)(Byte*);
using Update = void (*)(void*);
using Load = void (*)(NLStreamingManager*, uint32_t, const NLLoadFilter*, int);

struct MovementInputs {
    NLComponent component;
    Byte reserved[16];
    const float* direction;
    Byte reserved2[8];
    const float* length;
    Byte reserved3[8];
    bool supported;
    Byte reserved4[11];
    bool raising;
    Byte reserved5[11];
    bool jumping;
    Byte reservedJump[11];
    bool levitating;
    Byte reservedLevitate[47];
    bool aiming;
    Byte reservedAim[23];
    bool sprinting;
    Byte reservedSprint[59];
    bool slamming;
    Byte reservedSlam[59];
    bool crouching;
    Byte reservedCrouch[95];
    bool mantling;
    Byte reservedMantle[155];
    int model;
    Byte modelPin[8];
    float startAcceleration;
    Byte startAccelerationPin[8];
    float stopDeceleration;
    Byte stopDecelerationPin[8];
    float moveAcceleration;
    Byte moveAccelerationPin[8];
    float moveSmoothing;
    Byte reserved7[20];
    float verticalSpeed;
    Byte verticalSpeedPin[8];
    float turnDuration;
    Byte turnDurationPin[8];
    float idleTurnTolerance;
    Byte reserved8[84];
    float verticalAcceleration;
    Byte reservedTarget[164];
    AnimatedTarget animated;
};

struct MovementModel {
    NLComponent component;
    Byte reserved[128];
    float facingTarget[4];
    Byte reservedFacing[16];
    bool facing;
    Byte reservedMode[79];
    int mode;
    Byte modePin[8];
    float startAcceleration;
    Byte startAccelerationPin[8];
    float stopDeceleration;
    Byte stopDecelerationPin[8];
    float moveAcceleration;
    Byte moveAccelerationPin[8];
    float moveSmoothing;
    Byte moveSmoothingPin[8];
    float verticalSpeed;
    Byte reserved3[8];
    float verticalAcceleration;
    Byte verticalAccelerationPin[8];
    float turnDuration;
    Byte turnDurationPin[8];
    float idleTurnTolerance;
    Byte idleTurnTolerancePin[8];
    int animatedAction;
    Byte reservedTime[8];
    float animatedTime;
    Byte reservedTarget[20];
    NLTransform animatedWorld;
    Byte reservedVelocity[16];
    float animationVelocity[4];
};

struct GroundProbe {
    NLComponent component;
    Byte reserved[16];
    const bool* capsuleSupported;
    Byte reserved2[8];
    bool supported;
};

struct AnimationInputs {
    NLComponent component;
    Byte reserved[80];
    NLTransform movementWorldTarget;
    Byte reservedTime[16];
    float movementTimeTarget;
};

// MovementSystem's value pins (jump/flight, combat, posture, animation).
// The probe recomputes ground support at the restored capsule.
constexpr unsigned levitateActiveFlag = 2, slamActiveFlag = 13;
constexpr struct { unsigned offset; const char *producer, *output; } movementFlags[] = {
    {108, "AbilityJumpComponentState", "m_out_bIsRaising"}, {120, "AbilityJumpComponentState", "m_out_bIsActive"},
    {132, "AbilityLevitateComponentState", "m_out_bIsLevitating"}, {144, "AbilityLevitateComponentState", "m_out_bIsRaising"},
    {156, "AbilityLevitateComponentState", "m_out_bIsLowering"}, {168, "AbilityLevitateComponentState", "m_out_bTransitionedFromFall"},
    {180, "WeaponInputLogicComponentState", "m_out_bIsAiming"}, {192, "AbilityForwardShieldComponentState", "m_out_bIsActive"},
    {204, "AbilitySprintComponentState", "m_out_bIsActive"}, {216, "AbilityDodgeComponentState", "m_out_bIsActive"},
    {228, "AbilityMeleeComponentState", "m_out_bIsActive"}, {240, "AbilityMeleeComponentState", "m_out_bHasLockOn"},
    {252, "AbilityMeleeComponentState", "m_out_bHasInputLocked"}, {264, "AbilitySlamComponentState", "m_out_bIsActive"},
    {276, "GameHealthComponentState", "m_out_bIsDead"}, {288, "coregame::CharacterTimelineControlComponentState", "m_out_bIsActive"},
    {300, "coregame::LogicAnimationControlComponent", "m_out_bIsAnimatedMovement"},
    {312, "coregame::LogicAnimationControlComponent", "m_out_bIsGravityDisabled"},
    {324, "AbilityInputLogicComponentState", "m_out_bCrouch"}, {408, "FallComponentState", "m_out_bIsGrabbing"},
    {420, "MantleComponentState", "m_out_bIsActive"}, {432, "GameAnimationInputDamageComponent", "m_out_bAnimatedTargetDamageActive"}
};
constexpr unsigned flagCount = sizeof(movementFlags) / sizeof(movementFlags[0]);
// Reference pins: timeline shape/sweep/gravity and Fall's freeze gate.
constexpr unsigned switchOffsets[] = {496, 512, 528, 544};
struct Command {
    __declspec(align(16)) float direction[4];
    float length;
    float startPosition[4];
    uint32_t inputIndex;
    uint8_t teleport;
    bool flags[flagCount];
    bool switches[sizeof(switchOffsets)/sizeof(switchOffsets[0])];
    bool facing, hasAnimationMotion, capsuleSupported;
    float facingTarget[4];
    AnimatedTarget animated;
    NLTransform animationMotion;
    float animationVelocity[4];
};

struct AbilityPress {
    uint32_t input;
    bool down, pending;
};

static_assert(offsetof(MovementInputs, length) == 80 && offsetof(MovementInputs, jumping) == 120);
static_assert(offsetof(MovementInputs, levitating) == 132 && offsetof(MovementInputs, slamming) == 264);
static_assert(movementFlags[levitateActiveFlag].offset == offsetof(MovementInputs, levitating) &&
              movementFlags[slamActiveFlag].offset == offsetof(MovementInputs, slamming));
static_assert(offsetof(MovementInputs, model) == 576 && offsetof(MovementInputs, verticalAcceleration) == 760);
static_assert(offsetof(MovementInputs, moveSmoothing) == 624 && offsetof(MovementInputs, idleTurnTolerance) == 672);
static_assert(offsetof(MovementInputs, mantling) == 420 && offsetof(MovementInputs, animated) == 928);
static_assert(sizeof(AnimatedTarget) == 40 && offsetof(AnimatedTarget, action) == 36);
static_assert(offsetof(MovementModel, mode) == 288 && offsetof(MovementModel, verticalAcceleration) == 360);
static_assert(offsetof(MovementModel, moveSmoothing) == 336 && offsetof(MovementModel, idleTurnTolerance) == 384);
static_assert(offsetof(MovementModel, animatedAction) == 396 && offsetof(MovementModel, animatedWorld) == 432);
static_assert(offsetof(MovementModel, animationVelocity) == 480);
static_assert(offsetof(MovementModel, facingTarget) == 176 && offsetof(MovementModel, facing) == 208);
static_assert(offsetof(GroundProbe, capsuleSupported) == 64 && offsetof(GroundProbe, supported) == 80);
static_assert(offsetof(NLCharacterControllerState, requestedMovement) == 112);
static_assert(offsetof(AnimationInputs, movementWorldTarget) == 128 && offsetof(AnimationInputs, movementTimeTarget) == 176);
constexpr unsigned historySize = 64; // fixed movement steps, independent of the ten native input packets
Update updateSystem, replaySystem, updateProbe, updateModel, modelChanged, updateCapsule, interpolateMesh;
Update fixedCapsule;
struct {
    Byte* game;
    MovementInputs* system;
    MovementModel* model;
    const NLTransform* modelRequest;
    GroundProbe* probe;
    NLCharacterControllerState* capsule;
    AnimationInputs* animation;
    NLComponent *input, *jump, *mantle;
    NLComponent* abilities[6];
    Byte* weaponAnimationInput;
    Byte* abilityLogic;
    Byte* shieldActive;
    const Byte* aimPosition;
    WorldAbilityMotion authority;
    AbilityPress shieldPress, launchPress, compelPress;
    const Byte* flagSource[flagCount];
    const Byte *facingActive, *facingPosition;
    NLTransformComponent* root;
    NLCharacterMeshState* mesh;
    NLGameClientController* controller;
    uint64_t avatarID;
    uint32_t avatarHandle;
    Command history[historySize];
    unsigned next, count, replayRemaining;
    uint32_t replayAck;
    float visualError[3], remaining;
    uint8_t visualTeleport;
    bool meshOffset, wasSupported, firstReplayStep;
} local;

bool ownsAvatar()
{
    return local.controller && local.controller->base.avatarID == local.avatarID;
}

bool predictAbilityPress(AbilityPress& press, bool down, bool allowed, uint32_t index, bool confirmed)
{
    if (down && !press.down && allowed && (int32_t)(index - local.authority.input) > 0) {
        press.input = index;
        press.pending = true;
    }
    press.down = down;
    if ((int32_t)(local.authority.input - press.input) >= 0)
        press.pending = false;
    return confirmed || press.pending;
}

using CurrentState = const uint32_t* (*)(void*);
using SendAction = void (*)(void*, const uint32_t*, const void*, bool);

void landJump(Byte* jump)
{
    // The retail Jump support-change callback (A2B40) skips replicas.
    void* machine = jump + 208;
    if (**(const bool**)(jump + 96) && *at<CurrentState>(0xCE0810)(machine) == at<uint32_t>(0x116A2FC))
        at<SendAction>(0xCE0820)(machine, &at<uint32_t>(0x116A3A4), nullptr, false);
}

void landLevitation(Byte* levitate)
{
    // The retail support-change callback (CAE10) skips replicas. Apply its
    // landing action only on a live support edge, never during a replay probe.
    void* machine = levitate + 408;
    uint32_t state = *(*(CurrentState*)(local.game + 0xCE0810))(machine);
    if (!state || state == *(uint32_t*)(local.game + 0x116EF58) || state == *(uint32_t*)(local.game + 0x116EF5C))
        return; // still preparing or raising
    memset(levitate + 688, 0, 3 * sizeof(float));
    (*(SendAction*)(local.game + 0xCE0820))(machine, (uint32_t*)(local.game + 0x11702C8), nullptr, false);
}

void move(void* instance, Command* command)
{
    bool replay = command != nullptr;
    MovementInputs* system = ((MovementInputs**)instance)[1];
    Update update = replay ? replaySystem : updateSystem;
    if ((system->component.globalID >> 62) != 2 || system != local.system || !ownsAvatar()) {
        update(instance);
        return;
    }

    uint32_t index = replay ? command->inputIndex : local.controller->input.inputIndex;
    const float* direction = system->direction;
    const float* length = system->length;
    bool liveFlags[sizeof(Command::flags)];
    bool* liveSwitches[sizeof(Command::switches)];
    MovementModel* model = local.model;
    bool liveFacing = model->facing;
    float liveFacingTarget[4];
    AnimatedTarget liveTarget = system->animated;
    const WorldAbilityMotion& authority = local.authority;
    bool known = (authority.unlocks & 0x80) && authority.teleport == local.root->teleportSequence &&
                 (int32_t)(index - authority.input) >= 0;
    bool recordedHit = false;
    if (replay) {
        // Query the current client scene at the restored capsule. Advance only
        // locomotion: re-publishing a historical GameCharacterInput frame also
        // fires its shoot, use and ability pins and replaces the live camera input.
        void* probe = local.probe->component.instance;
        if (local.firstReplayStep) {
            // The capsule snapshot has no contact bit. At a ledge the ray
            // can miss while the capsule still touches the floor. Use the
            // recorded contact only if the restore agrees with that pose.
            float distanceSq = 0;
            for (unsigned i = 0; i < 3; i++) {
                float delta = local.root->world.position[i] - command->startPosition[i];
                distanceSq += delta * delta;
            }
            const bool*& capsuleSupported = local.probe->capsuleSupported;
            const bool* liveContact = capsuleSupported;
            const bool restoredContact = command->capsuleSupported && distanceSq <= 0.000001f;
            capsuleSupported = &restoredContact;
            updateProbe(probe);
            capsuleSupported = liveContact;
            local.firstReplayStep = false;
        } else {
            updateProbe(probe);
        }
        system->direction = command->direction;
        system->length = &command->length;
        system->animated = command->animated;
        memcpy(liveFacingTarget, model->facingTarget, sizeof(liveFacingTarget));
        memcpy(model->facingTarget, command->facingTarget, sizeof(command->facingTarget));
        model->facing = command->facing;
    } else {
        Byte* jump = (Byte*)local.jump;
        if (local.probe->supported && !local.wasSupported) {
            landJump(jump);
            if (local.abilities[4])
                landLevitation((Byte*)local.abilities[4]);
        }
        local.wasSupported = local.probe->supported;
        // Jump's fixed tick needs to know it left the ground, or it cancels after 0.3 s.
        if (jump[180] && !local.probe->supported)
            jump[492] = 1;
        if (local.count) {
            const Command& last = local.history[(local.next + historySize - 1) % historySize];
            if (last.teleport != local.root->teleportSequence || (int32_t)(index - last.inputIndex) < 0)
                local.count = 0;
        }
        command = &local.history[local.next];
        memcpy(command->direction, direction, sizeof(command->direction));
        command->length = *length;
        memcpy(command->startPosition, local.root->world.position, sizeof(command->startPosition));
        command->capsuleSupported = *local.probe->capsuleSupported;
        command->inputIndex = index;
        command->teleport = local.root->teleportSequence;
        command->hasAnimationMotion = false;
        memcpy(command->animationVelocity, model->animationVelocity, sizeof(command->animationVelocity));
        if (local.facingActive && local.facingPosition) {
            model->facing = *local.facingActive != 0;
            memcpy(model->facingTarget, local.facingPosition, sizeof(model->facingTarget));
        }
        // Shield gathering and Launch prop selection belong to the server.
        // Predict their movement on an eligible local press until the server
        // has processed that input, including a rejected press.
        if (local.abilityLogic && (local.authority.unlocks & 0x80) &&
            local.authority.teleport == command->teleport) {
            Byte* logic = local.abilityLogic;
            bool resource = **(const Byte**)(logic + 672) != 0;
            bool shield = predictAbilityPress(local.shieldPress, logic[768], logic[1008] && resource, index, local.authority.shield);
            bool launch = predictAbilityPress(local.launchPress, logic[744], logic[996] && resource, index, local.authority.launchStrafe);
            bool compel = predictAbilityPress(local.compelPress, logic[912], logic[984] && resource && local.authority.hasCompelTarget,
                                              index, local.authority.compelling);
            if (local.shieldActive)
                *local.shieldActive = shield;
            model->facing |= shield || launch || (compel && local.authority.hasCompelTarget);
            if (compel && local.authority.hasCompelTarget)
                memcpy(model->facingTarget, local.authority.target, sizeof(local.authority.target));
            else if ((shield || launch) && local.aimPosition)
                memcpy(model->facingTarget, local.aimPosition, sizeof(model->facingTarget));
        }
        command->facing = model->facing;
        memcpy(command->facingTarget, model->facingTarget, sizeof(command->facingTarget));
        local.next = (local.next + 1) % historySize;
        if (local.count < historySize)
            local.count++;
    }
    // The damage receiver runs on authority. Its animation event supplies
    // both the active pin and a target; the model snapshot alone lacks the event.
    if (known && authority.hit)
        system->animated = authority.hitTarget;
    if (!replay)
        command->animated = system->animated;
    for (unsigned i = 0; i < sizeof(command->flags); i++) {
        bool& flag = *(bool*)((Byte*)system + movementFlags[i].offset);
        liveFlags[i] = flag;
        if (replay)
            flag = command->flags[i];
        else if (local.flagSource[i])
            flag = *local.flagSource[i] != 0;
        if (known && movementFlags[i].offset == 432) {
            recordedHit = flag;
            flag = authority.hit != 0;
        } else if (known && movementFlags[i].offset == 276) {
            flag = authority.dead != 0;
        }
        if (!replay)
            command->flags[i] = flag;
    }
    for (unsigned i = 0; i < sizeof(command->switches); i++) {
        bool*& input = *(bool**)((Byte*)system + switchOffsets[i]);
        if (replay) {
            liveSwitches[i] = input;
            input = &command->switches[i];
        } else {
            command->switches[i] = *input;
        }
    }
    system->supported = local.probe->supported;
    update(instance);

    // The model's input pins are serialized independently. A restored input
    // may differ even when its source stayed constant and emitted no change.
    if (model->mode != system->model) {
        model->mode = system->model;
        // onMovementModelChange clears vertical velocity on entry to ground.
        modelChanged(model);
    }
    model->verticalSpeed = system->verticalSpeed;
    model->verticalAcceleration = system->verticalAcceleration;
    if (system->model == 4) {
        model->animatedWorld = *(NLTransform*)((Byte*)system + 688);
        model->animatedTime = *(float*)((Byte*)system + 736);
        model->animatedAction = *(int*)((Byte*)system + 748);
        if (!replay) {
            local.animation->movementWorldTarget = model->animatedWorld;
            local.animation->movementTimeTarget = model->animatedTime;
        }
    }

    if (replay) {
        // The snapshot restores the model's tuning, but the system keeps its
        // live outputs and only publishes values that change during this step.
        model->startAcceleration = system->startAcceleration;
        model->stopDeceleration = system->stopDeceleration;
        model->moveAcceleration = system->moveAcceleration;
        model->moveSmoothing = system->moveSmoothing;
        model->turnDuration = system->turnDuration;
        model->idleTurnTolerance = system->idleTurnTolerance;

        // updateAnimated seeds the model's exit velocity from the mixer.
        // Use the value from this command, then return the pin to the live tick.
        float velocity[4];
        if (system->model == 4) {
            memcpy(velocity, model->animationVelocity, sizeof(velocity));
            memcpy(model->animationVelocity, command->animationVelocity, sizeof(velocity));
        }
        updateModel(model->component.instance);
        if (system->model == 4)
            memcpy(model->animationVelocity, velocity, sizeof(velocity));
        // The animation graph advances once per live tick. Reapply the relative
        // request it produced for this command through the restored collider.
        // On an ordinary step the model can leave its output unchanged. Read
        // it even then: the collider pin can still contain a later melee lunge.
        NLTransform& request = local.capsule->requestedMovement;
        NLTransform liveRequest = request;
        if (known && authority.hit)
            memcpy(&request, authority.hitMotion, sizeof(request));
        else if (command->hasAnimationMotion && !recordedHit)
            request = command->animationMotion;
        else
            request = *local.modelRequest;
        updateCapsule(local.capsule->component.instance);
        request = liveRequest;
        system->animated = liveTarget;
        model->facing = liveFacing;
        memcpy(model->facingTarget, liveFacingTarget, sizeof(liveFacingTarget));
        system->direction = direction;
        system->length = length;
        for (unsigned i = 0; i < sizeof(command->flags); i++)
            *(bool*)((Byte*)system + movementFlags[i].offset) = liveFlags[i];
        for (unsigned i = 0; i < sizeof(command->switches); i++)
            *(bool**)((Byte*)system + switchOffsets[i]) = liveSwitches[i];
    } else if (known && authority.hit) {
        system->animated = liveTarget;
    }
}

void fixedUpdate(void* self) { move(self, nullptr); }

void replayUpdate(void* self)
{
    if (!ownsAvatar() || self != local.system->component.instance) {
        replaySystem(self);
        return;
    }

    // At high RTT the first native replay callback may be several steps after
    // the ack. Consume the actual fixed steps in order, even across that gap.
    uint32_t through = local.controller->input.inputIndex;
    while (local.replayRemaining) {
        Command& step = local.history[(local.next + historySize - local.replayRemaining) % historySize];
        if ((int32_t)(step.inputIndex - through) > 0)
            break;
        --local.replayRemaining;
        if ((int32_t)(step.inputIndex - local.replayAck) > 0 && step.teleport == local.root->teleportSequence)
            move(self, &step);
    }
}

void captureAnimationMotion(void* self)
{
    bool applyHit = false;
    NLTransform beforeHit{};
    if (ownsAvatar() && self == local.capsule->component.instance && local.count &&
        (local.system->model == 4 || *((Byte*)local.system + 264))) {
        Command& command = local.history[(local.next + historySize - 1) % historySize];
        if (command.inputIndex == local.controller->input.inputIndex && command.teleport == local.root->teleportSequence) {
            const WorldAbilityMotion& authority = local.authority;
            applyHit = authority.hit && command.teleport == authority.teleport && (int32_t)(command.inputIndex - authority.input) >= 0;
            if (applyHit) {
                // Damage root motion comes from the hit recipient's mixer on
                // authority. The guest has the target but no damage animation event.
                beforeHit = local.capsule->requestedMovement;
                memcpy(&local.capsule->requestedMovement, authority.hitMotion, sizeof(beforeHit));
            }
            command.animationMotion = local.capsule->requestedMovement;
            command.hasAnimationMotion = true;
        }
    }
    fixedCapsule(self);
    if (applyHit)
        local.capsule->requestedMovement = beforeHit;
}

Byte* pin(const Node* nodes, uint32_t count, uint32_t type, const char* name, Byte* game, bool value = false)
{
    for (uint32_t i = 0; i < count; i++) {
        if (nodes[i].type != type)
            continue;

        Byte* flow = nodes[i].flow;
        void* info = *(void**)(flow + 8);
        int index = (*(FindPin*)(game + 0xCDF7A8))(info, name);
        if (index >= 0) {
            const Byte* metadata = (*(Metadata*)(game + 0xCDE478))(info, index);
            return flow + *(const int*)(metadata + (value ? 244 : 236));
        }
    }
    return nullptr;
}

}

bool sharedComponent(uint32_t contentType)
{
    for (const auto& entry : movementComponents)
        if (entry.type == contentType)
            return true;
    return false;
}

void detach()
{
    local = {};
}

bool launchPickupAllowed()
{
    const auto* logic = local.abilityLogic;
    return ownsAvatar() && logic && (local.authority.unlocks & 0x80) &&
           local.authority.teleport == local.root->teleportSequence && !local.authority.dead &&
           logic[996] && **(const Byte* const*)(logic + 672);
}

static bool ownsComponent(void* instance)
{
    return ownsAvatar() && ((NLComponent**)instance)[1]->owner == local.root->component.owner;
}

void receiveAbilities(const WorldAbilityMotion& state)
{
    if (!ownsAvatar() || !(state.unlocks & 0x80) || state.teleport != local.root->teleportSequence)
        return;
    if (local.authority.teleport != state.teleport) {
        local.shieldPress = {};
        local.launchPress = {};
        local.compelPress = {};
    }
    if (local.weaponAnimationInput && local.authority.teleport == state.teleport && !state.dead &&
        state.weaponShotAge >= 0 && state.weaponShotAge < 0.1f &&
        state.weaponShotAge < local.authority.weaponShotAge) {
        // A restart of the native recoil clock marks an authority shot.
        local.weaponAnimationInput[401] = 1;
        *(float*)(local.weaponAnimationInput + 404) = 0;
    }
    local.authority = state;
    if (local.abilityLogic)
        for (unsigned i = 0; i < 7; i++)
            local.abilityLogic[1116 + 12*i] = (state.unlocks >> i) & 1;
}

void connect(NLEntity* avatar, NLGameClientController* controller, Byte* game, Byte* core)
{
    if (local.controller == controller && local.avatarID == avatar->globalID && local.avatarHandle == avatar->instanceHandle)
        return;
    detach();
    NLComponent** components = (NLComponent**)avatar->components.data;
    NLComponent* blueprintState = nullptr;
    for (uint32_t i = 0; i < avatar->components.count; i++)
        if (components[i]->vtable == core + 0x5AD170)
            blueprintState = components[i];

    if (!blueprintState)
        return;

    Blueprint* blueprint = *(Blueprint**)((Byte*)blueprintState + 232);
    if (!blueprint)
        return;

    // Same external vector storage as BlueprintComponentState::connectBlueprint.
    // The fingerprinted player layer has 75 components, each with at most two nodes.
    Node storage[256];
    void* updates[256][2];
    NLVector nodes{storage, 0, 256, 2}, pins{updates, 0, 256, 2}, noSystems{};
    Byte lock;
    (*(Lock*)(core + 0x58DEF0))(&lock, false);
    ((GetNodes)(core + 0xB42D0))(avatar, blueprintState, &nodes, &pins);

    CRC crc = *(CRC*)(game + 0xCE0730);
    const uint32_t capsule = crc("coregame::CharacterControllerComponentState", 0);
    const uint32_t transform = crc("coregame::TransformComponentState", 0);
    const uint32_t collision = crc("coregame::DynamicCollisionComponentState", 0);
    const uint32_t mantle = crc("MantleComponentState", 0);
    const uint32_t fallState = crc("FallComponentState", 0);
    const uint32_t modelState = crc("coregame::MovementModelComponentState", 0);
    const uint32_t animState = crc("coregame::AnimationSystemComponentState", 0);
    const uint32_t animInput = crc("GameAnimationInputMovementComponent", 0);
    const uint32_t animAbility = crc("GameAnimationInputAbilityComponent", 0);
    const uint32_t animWeapon = crc("GameAnimationInputWeaponComponent", 0);
    const uint32_t animOutput = crc("GameAnimationOutputComponent", 0);
    const uint32_t melee = crc("AbilityMeleeComponentState", 0);
    const uint32_t animLogic = crc("coregame::LogicAnimationControlComponent", 0);
    const uint32_t animSystem = crc("coregame::AnimationSystemComponent", 0);
    const uint32_t inputLogic = crc("AbilityInputLogicComponentState", 0);
    constexpr unsigned componentCount = sizeof(movementComponents) / sizeof(movementComponents[0]);
    uint32_t destinations[componentCount * 2];
    for (unsigned i = 0; i < componentCount; i++) {
        char name[80];
        sprintf_s(name, "%sState", movementComponents[i].name);
        destinations[2*i] = crc(movementComponents[i].name, 0);
        destinations[2*i + 1] = crc(name, 0);
    }
    const uint32_t slam = crc("AbilitySlamComponentState", 0);
    const uint32_t weapon = crc("WeaponInputLogicComponentState", 0);
    uint32_t abilities[] = {crc("AbilityDodgeComponentState", 0), crc("AbilitySprintComponentState", 0),
                             crc("AbilityForwardShieldComponentState", 0), crc("AbilityMeleeComponentState", 0),
                             crc("AbilityLevitateComponentState", 0), slam};
    static_assert(sizeof(abilities) / sizeof(*abilities) == sizeof(local.abilities) / sizeof(*local.abilities));

    Byte* systemFlow = nullptr;
    Byte* capsuleFlow = nullptr;
    void* animationInput = nullptr;
    Byte* abilityAnimationInput = nullptr;
    NLComponent* fall = nullptr;
    for (uint32_t i = 0; i < nodes.count; i++) {
        const Node& node = storage[i];
        Byte* info = *(Byte**)(node.flow + 8);
        NLComponent* state = (NLComponent*)(node.flow + *(int*)(info + 20));
        if (node.type == capsule) local.capsule = (NLCharacterControllerState*)state;
        else if (node.type == inputLogic) local.abilityLogic = (Byte*)state;
        else if (node.type == crc("coregame::CharacterControllerComponent", 0)) capsuleFlow = node.flow;
        else if (node.type == mantle) local.mantle = state;
        else if (node.type == fallState) fall = state;
        else if (node.type == animState) local.animation = (AnimationInputs*)state;
        else if (node.type == animInput) animationInput = state;
        else if (node.type == animAbility) abilityAnimationInput = (Byte*)state;
        else if (node.type == animWeapon) local.weaponAnimationInput = (Byte*)state;
        else if (node.type == transform) local.root = (NLTransformComponent*)state;
        else if (node.type == crc("coregame::MovementModelComponentState", 0)) local.model = (MovementModel*)state;
        else if (node.type == crc("coregame::MeshComponentState", 0)) local.mesh = (NLCharacterMeshState*)state;
        else if (node.type == crc("LocomotionProbeComponentState", 0)) local.probe = (GroundProbe*)state;
        else if (node.type == crc("GameCharacterInputComponentState", 0)) local.input = state;
        else if (node.type == crc("AbilityJumpComponentState", 0)) local.jump = state;
        else if (node.type == crc("MovementSystemComponentState", 0)) local.system = (MovementInputs*)state;
        else if (node.type == crc("MovementSystemComponent", 0)) systemFlow = node.flow;
        for (unsigned j = 0; j < sizeof(abilities) / sizeof(*abilities); j++)
            if (node.type == abilities[j])
                local.abilities[j] = state;
    }
    if (!systemFlow || !capsuleFlow || !animationInput || !local.animation || !local.mantle || !local.system || !local.root || !local.model || !local.capsule || !local.probe || !local.input || !local.jump ||
        !local.probe->component.instance || !local.model->component.instance || !local.capsule->component.instance) {
        detach();
        (*(Unlock*)(core + 0x58DEF8))(&lock);
        return;
    }

    void* info = *(void**)(systemFlow + 8);
    FindPin find = *(FindPin*)(game + 0xCDF7A8);
    Metadata metadata = *(Metadata*)(game + 0xCDE478);
    Update* tick = (Update*)(metadata(info, find(info, "m_update")) + 112);
    Update* replay = (Update*)(metadata(info, find(info, "m_updateResimulation")) + 112);
    void* capsuleInfo = *(void**)(capsuleFlow + 8);
    Update* capsuleTick = (Update*)(metadata(capsuleInfo, find(capsuleInfo, "m_updateCharacterControllers")) + 112);
    if (!updateSystem) {
        updateSystem = (Update)(game + 0x42DBA0);
        replaySystem = (Update)(game + 0x42DB60);
        updateProbe = (Update)(game + 0x14ED20);
        updateModel = (Update)(core + 0x1562F0);
        modelChanged = (Update)(core + 0x155E40);
        updateCapsule = (Update)(core + 0xBF9E0);
        fixedCapsule = (Update)(core + 0xBFB20);
        interpolateMesh = (Update)(core + 0x14FA90);
    }
    Byte* root = pin(storage, nodes.count, crc("coregame::BlueprintComponentState", 0), "m_updateResimulation", game);
    Byte* step = pin(storage, nodes.count, crc("MovementSystemComponent", 0), "m_updateResimulation", game);
    local.modelRequest = (const NLTransform*)pin(storage, nodes.count, modelState, "m_out_tMovement", game, true);
    if (!root || !step || !local.modelRequest || (*tick != updateSystem && *tick != fixedUpdate) || (*replay != replaySystem && *replay != replayUpdate) ||
        (*capsuleTick != fixedCapsule && *capsuleTick != captureAnimationMotion)) {
        detach();
        (*(Unlock*)(core + 0x58DEF8))(&lock);
        return;
    }

    // Use Jesse's shipped connections in base-to-derived override order.
    // Only the owning avatar publishes a collider pose.
    const bool guest = (avatar->globalID & ~(3ULL << 62)) == playerLayer::guestJesse;
    Blueprint** bases = (Blueprint**)blueprint->inheritance.data;
    for (uint32_t i = blueprint->inheritance.count; i-- > 0;) {
        const NLVector& table = bases[i]->server.resolved;
        Connection* entries = (Connection*)table.data;
        for (uint32_t j = 0; j < table.count; j++) {
            Connection& edge = entries[j];
            // The guest's impact hook keeps the native effects and ground
            // query local; its hit event must never submit a gameplay blast.
            if (!guest && edge.sourceType == animOutput && edge.targetType == melee)
                continue;
            bool movement = edge.sourceType == capsule && (edge.targetType == transform || edge.targetType == collision);
            movement |= edge.targetType == inputLogic || edge.targetType == weapon;
            movement |= edge.sourceType == slam && edge.targetType == animState;
            movement |= edge.sourceType == modelState && (edge.targetType == animState || edge.targetType == animLogic);
            movement |= edge.sourceType == animInput && edge.targetType == animLogic;
            movement |= edge.sourceType == animWeapon && (edge.targetType == animLogic || edge.targetType == animSystem);
            for (uint32_t type : destinations)
                movement |= edge.targetType == type;
            if (movement) {
                Connections one{{}, {&edge, 1, 1, 2}};
                ((ConnectTable)(core + 0xB4420))(bases[i], &one, &nodes, &noSystems,
                                                  edge.sourceKind == 2 || edge.targetKind == 2);
            }
        }
    }
    local.game = game;
    local.controller = controller;
    for (unsigned i = 0; i < flagCount; i++)
        local.flagSource[i] = pin(storage, nodes.count, crc(movementFlags[i].producer, 0), movementFlags[i].output, game, true);
    uint32_t facing = crc("FacingTargetComponentState", 0);
    local.shieldActive = pin(storage, nodes.count, crc("AbilityForwardShieldComponentState", 0), "m_out_bIsActive", game, true);
    local.aimPosition = pin(storage, nodes.count, crc("TargetSelectorComponentState", 0), "m_out_vAnimAimPosition", game, true);
    local.facingActive = pin(storage, nodes.count, facing, "m_out_bIsFacingTarget", game, true);
    local.facingPosition = pin(storage, nodes.count, facing, "m_out_vFacingTargetPosition", game, true);
    local.avatarID = avatar->globalID;
    local.avatarHandle = avatar->instanceHandle;
    *tick = fixedUpdate;
    *replay = replayUpdate;
    *capsuleTick = captureAnimationMotion;
    ConnectPin link = *(ConnectPin*)(game + 0xCDE5D8);
    link(root, step, false);
    // Both climb components need their animation event indices when the
    // interpolator is already live before the owner's pins are connected.
    ((Update)(game + 0x18B5F0))(local.mantle->instance);
    if (fall && fall->instance)
        ((Update)(game + 0x2B1410))(fall->instance);
    (*(Update*)(game + 0xD4DD90))(animationInput);
    if (abilityAnimationInput)
        ((Update)(game + 0x311200))(abilityAnimationInput);
    if (abilityAnimationInput && guest) {
        // Supply the native Launch animation pins without starting the
        // server-only ability state machine in the presentation world.
        *(const Byte**)(abilityAnimationInput + 192) = &local.authority.launchActive;
        *(const int**)(abilityAnimationInput + 224) = &local.authority.launchStage;
        *(const float**)(abilityAnimationInput + 240) = local.authority.launchTarget;
        *(const int**)(abilityAnimationInput + 256) = &local.authority.launchEndReason;
    }
    if (local.weaponAnimationInput)
        ((Update)(game + 0x31EB20))(local.weaponAnimationInput);
    (*(Unlock*)(core + 0x58DEF8))(&lock);
}

unsigned excludeDelayed(uint8_t manager, uint32_t* ids)
{
    unsigned count = 0;
    if (ownsAvatar()) {
        NLComponent* states[] = {&local.root->component, &local.capsule->component, &local.model->component, &local.probe->component,
                                 &local.system->component, local.input, local.jump, local.mantle};
        static_assert(sizeof(states) / sizeof(*states) + sizeof(local.abilities) / sizeof(*local.abilities) == maxReconciled);
        for (NLComponent* state : states)
            if (state->networkUpdateState == 1 && (state->networkID >> 24) == manager)
                ids[count++] = state->networkID;
        for (NLComponent* state : local.abilities)
            if (state && state->networkUpdateState == 1 && (state->networkID >> 24) == manager)
                ids[count++] = state->networkID;
    }
    return count;
}

static void loadPredictedFrame(NLStreamingManager* manager, uint32_t frame, const NLLoadFilter* filter, int role)
{
    Load original = (Load)(networkImage + 0x3FC50);
    uint32_t ids[maxReconciled];
    unsigned count = role == 1 && filter->mode == 2 && manager->initialFrame != UINT32_MAX ?
                     excludeDelayed(manager->index, ids) : 0;
    if (!count) {
        original(manager, frame, filter, role);
        return;
    }

    const NLVector& selected = *filter->networkIDs;
    uint32_t all[maxReconciled];
    uint32_t* rest = (uint32_t*)_malloca(selected.count * sizeof(uint32_t));
    if (!rest) {
        original(manager, frame, filter, role);
        return;
    }
    NLVector movement{all, 0, maxReconciled, 2}, remaining{rest, 0, selected.count, 2};
    for (uint32_t i = 0; i < selected.count; i++) {
        uint32_t id = ((uint32_t*)selected.data)[i];
        unsigned j = 0;
        while (j < count && ids[j] != id)
            j++;
        if (j == count)
            rest[remaining.count++] = id;
        // Restore the physical state. The live ability machines already ran
        // each retained input; replay consumes their recorded movement outputs.
        else if (id == local.root->component.networkID || id == local.capsule->component.networkID ||
                 id == local.model->component.networkID || id == local.probe->component.networkID ||
                 id == local.system->component.networkID)
            all[movement.count++] = id;
    }
    NLLoadFilter other{2, &remaining, filter->propagate};
    original(manager, frame, &other, role);
    _freea(rest);

    // Changed-only loads compare two server frames. Even an idle server
    // frame must overwrite a capsule/model that moved locally since the ack.
    if (movement.count) {
        NLLoadFilter owned{2, &movement, filter->propagate};
        ((Load)(networkImage + 0x40100))(manager, frame, &owned, role);
    }
}

static void reconcileMovement(NLMultiplayerClient* client)
{
    auto simulate = (void (*)(NLMultiplayerClient*))(image + restoreAndReplay);
    if (!ownsAvatar()) {
        simulate(client);
        return;
    }

    NLTransformComponent* root = local.root;
    uint8_t teleport = root->teleportSequence;
    NLTransform before = root->world;
    local.replayAck = client->inputFrame;
    local.replayRemaining = local.count;
    local.firstReplayStep = true;
    simulate(client); // restore the ack and finish all retained fixed steps
    local.replayRemaining = 0;
    if (!ownsAvatar() || root != local.root)
        return;

    float delta[3], distanceSq = 0;
    for (unsigned i = 0; i < 3; i++) {
        delta[i] = before.position[i] - root->world.position[i];
        distanceSq += delta[i] * delta[i];
    }
    if (teleport != root->teleportSequence || distanceSq >= 1.0f) {
        local.remaining = 0;
    } else if (distanceSq > 0.000001f) {
        float errorSq = 0;
        for (unsigned i = 0; i < 3; i++) {
            float previous = local.remaining && local.visualTeleport == teleport ? local.visualError[i] : 0;
            local.visualError[i] = previous + delta[i];
            errorSq += local.visualError[i] * local.visualError[i];
        }
        local.remaining = errorSq < 1.0f ? 0.1f : 0;
        local.visualTeleport = teleport;
    }
}

static void renderCorrectedMovement(NLInGameState* state, const uint32_t* action, void (*update)(NLInGameState*, const uint32_t*),
                                    NLPlayerCameraRig* camera, float deltaTime)
{
    if ((!local.remaining && !local.meshOffset) || !ownsAvatar() || !camera || !camera->tailCamera || !camera->firstPersonCamera) {
        update(state, action);
        return;
    }

    float remaining = fmaxf(0, local.remaining - deltaTime);
    if (local.root->teleportSequence != local.visualTeleport)
        remaining = 0;
    float weight = local.remaining > 0 ? remaining / local.remaining : 0;
    for (float& value : local.visualError)
        value *= weight;
    local.remaining = remaining;

    // Both camera nodes store copies of their follow transforms. Offset those
    // inputs before the native look and obstruction tests, never the final eye.
    float* follow[] = {(float*)((Byte*)camera->tailCamera + 192), (float*)((Byte*)camera->tailCamera + 240),
                       (float*)((Byte*)camera->firstPersonCamera + 96), (float*)((Byte*)camera->firstPersonCamera + 144)};
    float saved[4][3];
    for (unsigned i = 0; i < 4; i++) {
        memcpy(saved[i], follow[i], sizeof(saved[i]));
        for (unsigned j = 0; j < 3; j++)
            follow[i][j] += local.visualError[j];
    }
    update(state, action);
    for (unsigned i = 0; i < 4; i++)
        memcpy(follow[i], saved[i], sizeof(saved[i]));

    // A stationary mesh may have unsubscribed from variable updates. Publish
    // the final zero offset too. Only the renderer reads these temporary pins.
    local.meshOffset = remaining > 0;
    NLCharacterMeshState* mesh = local.mesh;
    NLCharacterMeshInstance* instance = mesh ? (NLCharacterMeshInstance*)mesh->component.instance : nullptr;
    if (instance && instance->renderObject) {
        const NLTransform* current = mesh->currentWorld;
        const NLTransform* previous = mesh->previousWorld;
        NLTransform now = *current, last = previous ? *previous : *current;
        for (unsigned i = 0; i < 3; i++) {
            now.position[i] += local.visualError[i];
            last.position[i] += local.visualError[i];
        }
        mesh->currentWorld = &now;
        mesh->previousWorld = &last;
        interpolateMesh(instance);
        mesh->currentWorld = current;
        mesh->previousWorld = previous;
    }
}

bool suppressLocomotionCameraBone()
{
    if (!ownsAvatar() || local.authority.dead || local.system->model == 4)
        return false;

    // Read the live ability outputs; reconciliation restores the movement inputs.
    const Byte* levitate = local.flagSource[levitateActiveFlag];
    const Byte* slam = local.flagSource[slamActiveFlag];
    return !(levitate ? *levitate != 0 : local.system->levitating) &&
           !(slam ? *slam != 0 : local.system->slamming);
}

void render(NLInGameState* state, const uint32_t* action, void (*update)(NLInGameState*, const uint32_t*),
            NLPlayerCameraRig* camera, float deltaTime)
{
    lan::renderWithCameraOverride(renderCorrectedMovement, state, action, update, camera, deltaTime);
}

typedef void (*SetupMovementAnimation)(Byte* component);

static void setupMovementAnimation(Byte* component)
{
    // P7 supplies mixer parameters on the server. An owning client connects
    // them when assigned its avatar; an unowned replica keeps the null pin.
    if (**(void***)(component + 120))
        ((SetupMovementAnimation)(image + 0x31B230))(component);
}

void installHooks(Byte* game, Byte* network, size_t reconcileSlot, size_t loadPredictedFrameSlot)
{
    image = game;
    networkImage = network;

    // Take the same input response curve as the server, including when
    // processing a retained input for the owning client.
    image[clientInputLengthBranch + 2] = 0x0A;
    FlushInstructionCache(GetCurrentProcess(), image + clientInputLengthBranch, sizeof(skipInputLength));
    at<SetupMovementAnimation>(movementAnimationSetupSlot) = &setupMovementAnimation;
    lan::installPredictionWorkarounds(ownsComponent);
    at<void (*)(NLMultiplayerClient*)>(reconcileSlot) = &reconcileMovement;
    *(Load*)(networkImage + loadPredictedFrameSlot) = &loadPredictedFrame;
}
}
