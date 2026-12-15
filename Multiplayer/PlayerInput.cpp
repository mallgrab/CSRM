#include "MultiplayerInternal.h"
#include <intrin.h>
#include <math.h>

namespace lan {

constexpr size_t updateTarget = 0x543880;
constexpr size_t firingLOSSlot = 0xCDB138;
using FiringLOS = bool (*)(NLEntity*, const float*, const float*, bool, const uint64_t*,
                           void*, NLPhysicsQueryHit*, bool);
static FiringLOS firingLOS;
static thread_local uint64_t reticleOwner, reticleHit;
static thread_local ULONGLONG reticleSampleAt;

using RaycastShape = unsigned (*)(const NLVec3*, const NLVec3*, const NLPxCapsule*, const NLPxPose*,
                                  float, const uint16_t*, unsigned, NLPxSweepHit*);
static RaycastShape raycastShape;

static uint64_t peerUnderReticle(NLEntity* owner, const float* from, const float* to, const NLPhysicsQueryHit& hit)
{
    int slot = avatarSlot(owner->globalID | serverOwner);
    if (slot < 0)
        return 0;
    NLEntity* peer = avatarForSlot(clientOwner, 1 - slot);
    if (!peer || peer->hideReasons)
        return 0;
    const NLComponent* controller = componentWithTable(peer, coreImage + 0x5AEA18);
    const auto* instance = controller ? (const NLCharacterController*)controller->instance : nullptr;
    NLTransformComponent* root = entityTransform(peer);
    if (!instance || !instance->physics || !root)
        return 0;
    const NLControllerShape* shape = instance->physics->shape;
    if (!shape)
        return 0;
    NLVec3 start{from[0], from[1], from[2]};
    NLVec3 direction{to[0] - start.x, to[1] - start.y, to[2] - start.z};
    float reach = sqrtf(direction.x*direction.x + direction.y*direction.y + direction.z*direction.z);
    if (reach < .001f)
        return 0;
    direction = {direction.x / reach, direction.y / reach, direction.z / reach};
    if (hit.hit) {
        if (!(hit.fraction > 0 && hit.fraction <= 1))
            return 0;
        reach *= hit.fraction;
    }

    // The guest can have a visible peer without firing hitboxes in its scene.
    // Test the peer's native controller dimensions only up to the scene hit.
    NLPxCapsule capsule{2, shape->radius, shape->height * .5f};
    const float* position = root->world.position;
    constexpr float halfSqrt2 = .70710678f;
    NLPxPose pose{{0, 0, halfSqrt2, halfSqrt2},
                  {position[0], position[1] + capsule.halfHeight + capsule.radius, position[2]}};
    NLPxSweepHit result{};
    const uint16_t flags = 0;
    return raycastShape(&start, &direction, &capsule, &pose, reach, &flags, 1, &result) ? peer->globalID & ~serverOwner : 0;
}

static bool traceReticleHit(NLEntity* owner, const float* from, const float* to, bool option, const uint64_t* ignore,
                            void* scene, NLPhysicsQueryHit* hit, bool last)
{
    bool clear = firingLOS(owner, from, to, option, ignore, scene, hit, last);
    if (_ReturnAddress() == image + 0x543BFB && owner->globalID == followedAvatar) {
        reticleOwner = owner->globalID;
        reticleSampleAt = GetTickCount64();
        reticleHit = 0;
        if (hit->hit && hit->entityHandle) {
            using Lookup = NLEntity* (*)(void*, uint32_t);
            NLEntity* target = at<Lookup>(0xCE0CA0)(at<void**>(0xCE0CB8)[0], hit->entityHandle);
            if (target && !target->hideReasons)
                reticleHit = target->globalID & ~serverOwner;
        }
        if (!hosting && avatarSlot(reticleHit | serverOwner) < 0) {
            uint64_t peer = peerUnderReticle(owner, from, to, *hit);
            if (peer)
                reticleHit = peer;
        }
    }
    return clear;
}

bool installReticleTargeting()
{
    constexpr char name[] = "?hasFiringLOSToPositionWithResult@GameHelper@coregame@@SA_NPEAVGameObjectState@r@@VSIMDVector@m@@1_NAEBVGlobalID@4@PEAVPhysicsScene@physics@@AEAURayCastResult@9@2@Z";
    constexpr char ray[] = "?raycast@PxGeometryQuery@physx@@SAIAEBVPxVec3@2@0AEBVPxGeometry@2@AEBVPxTransform@2@MV?$PxFlags@W4Enum@PxHitFlag@physx@@G@2@IPEIAUPxRaycastHit@2@@Z";
    raycastShape = (RaycastShape)GetProcAddress(GetModuleHandleW(L"physx3common_x64.dll"), ray);
    firingLOS = (FiringLOS)GetProcAddress((HMODULE)coreImage, name);
    if (!raycastShape || !firingLOS || at<FiringLOS>(firingLOSSlot) != firingLOS)
        return false;
    WritableRegion entry(firingLOSSlot, sizeof(firingLOS));
    if (!entry.writable)
        return false;
    at<FiringLOS>(firingLOSSlot) = &traceReticleHit;
    return true;
}

bool localReticleHit(uint64_t& target)
{
    target = reticleHit;
    return followedAvatar && reticleOwner == followedAvatar && GetTickCount64() - reticleSampleAt < 250;
}

void clearReticleHit()
{
    reticleOwner = 0;
}

void updateInputTarget(NLEntity* avatar, const NLCharacterInputFrame* frame)
{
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

void readServerInput(NLGameServerController* controller, void* buffer)
{
    readReplayServerInput(controller, buffer);
    if (controller->publishedInput && controller->base.avatarID) {
        NLEntity* avatar = (NLEntity*)findObject(globalIDMap(), &controller->base.avatarID);
        if (avatar)
            updateInputTarget(avatar, controller->publishedInput);
    }
}

static void fireRoundWeapon(NLComponent* action, uint32_t shooterHandle, const float* target, float spread, float charge)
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

void bindPlayerPins(playerLayer::Mode mode)
{
    bindPlayerDeathPin();

    if (mode != playerLayer::cooperative) {
        NLFlowNodeType* type = at<FlowType>(0xCE0350)(at<uint32_t>(0x1188F68));
        int index = at<PinByName>(0xCDF7A8)(type, "m_in_funcTriggerAction");

        if (index >= 0) {
            NLWeaponRayPin* pin = (NLWeaponRayPin*)(at<PinAt>(0xCDE478)(type, index));

            if (pin->fire == (void (*)(NLComponent*, uint32_t, const float*, float, float))(image + 0x399480))
                pin->fire = &fireRoundWeapon;
        }
    }
}

}
