#include "MultiplayerInternal.h"
#include <math.h>

namespace lan {

uint64_t spawnedWeapons[playerLimit];
static uint32_t animatedWeapon[playerLimit], animatedOwner[playerLimit];
static uint64_t spawnedShieldRocks[shieldRockLimit];
static SRWLOCK shieldLock = SRWLOCK_INIT;
static struct ShieldView {
    NLTransform from, to;
    uint64_t id, relative;
} shieldView[shieldRockLimit];
static unsigned shieldViewCount;
static ULONGLONG shieldSampleTime;
static float shieldOrigin[3];

void collectEquippedWeapon(ArchetypeReplica& equipped, const NLGameInventory* inventory)
{
    if (inventory && inventory->equippedID) {
        NLEntity* weapon = entityForID(inventory->equippedID);

        if (weapon)
            equipped = {weapon->globalID & ~serverOwner, weapon->archetypeID};
    }
}

void restoreRespawnWeapon(NLEntity* avatar)
{
    const auto* inventory = (const NLGameInventory*)componentWithTable(avatar, image + 0xD54C88);
    if (!inventory || (inventory->equippedID & serverOwner) != serverOwner)
        return;
    NLEntity* weapon = entityForID(inventory->equippedID);
    if (!weapon)
        return;
    const auto* item = (const NLItemState*)componentWithTable(weapon, coreImage + 0x5C0588);
    if (!item || item->holder != avatar->instanceHandle)
        return;

    const unsigned type = ((unsigned (*)())(image + 0x3B62F0))();
    auto* state = at<NLGameWeaponState* (*)(NLEntity*, unsigned)>(0xCE0C80)(weapon, type);
    if (state && (state->dropped || state->dropPending)) {
        // Death drops the weapon, but LAN respawns reuse it. Let the native
        // weapon update restore held collision, bone attachment and effects.
        state->requestedDrop = false;
        state->dropPending = true;
    }
}

static bool loadedWeaponArchetype(uint64_t id)
{
    if ((id & (serverOwner | 0x3fff)) != 0x4D)
        return false;

    NLArchetype* definition = (NLArchetype*)findObject(globalIDMap(), &id);

    if (definition) {
        void*** parts = (void***)definition->components.data;

        for (uint32_t i = 0; i < definition->components.count; i++) {
            if (*parts[i] == image + 0xDC0A50) // content::GameWeaponComponent
                return true;
        }
    }

    return false;
}

void applyEquippedWeapons(const GameplayFrame& frame)
{
    for (int slot = 0; slot < playerLimit; slot++) {
        const ArchetypeReplica& equipped = frame.equipment[slot];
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

        if (!id) {
            animatedWeapon[slot] = 0;
            continue;
        }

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

            NLComponent* animation = componentWithTable(avatar, image + 0xD4E2F0);
            if (animation && animation->instance && instantiated(weapon) &&
                (animatedWeapon[slot] != weapon->instanceHandle || animatedOwner[slot] != avatar->instanceHandle)) {
                auto* input = (Byte*)animation->instance;
                // The native pin can cache the equipped ID before its replica
                // exists, leaving equippedWeaponId at the no-weapon default.
                *(uint64_t*)(input + 408) = 0;
                callStateMethod(0x31EAE0, input);
                if (*(const uint64_t*)(input + 408) == id) {
                    animatedWeapon[slot] = weapon->instanceHandle;
                    animatedOwner[slot] = avatar->instanceHandle;
                }
            }
        }
    }
}

static NLDynamicCollision* rockCollision(NLEntity* rock)
{
    NLComponent* component = componentWithTable(rock, coreImage + 0x5BD6E8);
    return component ? (NLDynamicCollision*)component->instance : nullptr;
}

static void collectShieldRock(GameplayFrame& frame, uint32_t handle, uint8_t heldBy, bool pooled)
{
    NLEntity* rock = serverEntity(handle);
    if (!rock || rock->hideReasons || !propOrActorID(rock->globalID & ~serverOwner))
        return;
    const uint64_t id = rock->globalID & ~serverOwner;
    for (unsigned i = 0; i < frame.shieldRockCount; i++) {
        auto& sample = frame.shieldRocks[i];
        if (sample.id != id)
            continue;
        sample.pooled = sample.pooled || pooled;
        if (heldBy)
            sample.heldBy = heldBy;
        return;
    }
    const auto* collision = rockCollision(rock);
    if (frame.shieldRockCount == shieldRockLimit || !collision || !collision->package ||
        !collision->package->inScene || collision->package->bodies.count != 1)
        return;
    NLTransform pose;
    using MeshPose = NLTransform* (*)(const NLCollisionPackage*, NLTransform*, float);
    ((MeshPose)(physicsImage + 0x086A90))(collision->package, &pose, 1.0f);
    ShieldRockPose& sample = frame.shieldRocks[frame.shieldRockCount++];
    sample.id = id;
    sample.archetype = rock->archetypeID;
    memcpy(sample.position, pose.position, sizeof(sample.position));
    memcpy(sample.rotation, pose.rotation, sizeof(sample.rotation));
    sample.heldBy = heldBy;
    sample.pooled = pooled;
}

void collectShieldRocks(GameplayFrame& frame)
{
    const NLShieldAbility* shields[playerLimit]{};
    for (int slot = 0; slot < playerLimit; slot++) {
        NLEntity* avatar = avatarForSlot(serverOwner, slot);
        if (!avatar)
            continue;
        shields[slot] = (const NLShieldAbility*)componentWithTable(avatar, image + 0xCFA520);
        if (const auto* root = entityTransform(avatar))
            memcpy(frame.shieldOrigin[slot], root->world.position, sizeof(frame.shieldOrigin[slot]));
        if (const auto* shield = shields[slot]) {
            const auto* held = (const NLShieldObject*)shield->heldObjects.data;
            for (unsigned i = 0; i < shield->heldObjects.count; i++)
                collectShieldRock(frame, held[i].propHandle, (uint8_t)(slot + 1), false);
        }
    }
    for (const auto* shield : shields) {
        if (!shield)
            continue;
        const auto* rocks = (const NLShieldRock*)shield->rockPool.data;
        for (unsigned i = 0; i < shield->rockPool.count; i++)
            collectShieldRock(frame, rocks[i].propHandle, 0, true);
    }
}

static void interpolateShield(const ShieldView& view, float alpha, NLTransform& pose)
{
    if (alpha >= 1) {
        pose = view.to;
        return;
    }
    float dot = 0, norm = 0;
    for (unsigned i = 0; i < 4; i++)
        dot += view.from.rotation[i] * view.to.rotation[i];
    const float sign = dot < 0 ? -1.0f : 1.0f;
    for (unsigned i = 0; i < 4; i++) {
        pose.rotation[i] = (1 - alpha) * view.from.rotation[i] + alpha * sign * view.to.rotation[i];
        norm += pose.rotation[i] * pose.rotation[i];
    }
    const float scale = 1.0f / sqrtf(norm);
    for (unsigned i = 0; i < 4; i++)
        pose.rotation[i] *= scale;
    for (unsigned i = 0; i < 3; i++)
        pose.position[i] = view.from.position[i] + alpha * (view.to.position[i] - view.from.position[i]);
}

void renderShieldRock(uint64_t id, NLTransform& mesh, float fraction)
{
    AcquireSRWLockShared(&shieldLock);
    for (unsigned i = 0; i < shieldViewCount; i++) {
        const ShieldView& rock = shieldView[i];
        if (rock.id != id)
            continue;
        const float spare = mesh.position[3];
        interpolateShield(rock, (GetTickCount64() - shieldSampleTime) * 0.03f, mesh);
        mesh.position[3] = spare;
        if (rock.relative) {
            for (unsigned j = 0; j < 3; j++)
                mesh.position[j] += shieldOrigin[j];
            NLEntity* avatar = entityForID(followedAvatar);
            const auto* root = avatar ? entityTransform(avatar) : nullptr;
            if (root) {
                float delta[3], distanceSq = 0;
                for (unsigned j = 0; j < 3; j++) {
                    delta[j] = root->previousWorld.position[j] + fraction *
                        (root->world.position[j] - root->previousWorld.position[j]) - shieldOrigin[j];
                    distanceSq += delta[j] * delta[j];
                }
                const float scale = distanceSq > 4 ? 2 / sqrtf(distanceSq) : 1;
                for (unsigned j = 0; j < 3; j++)
                    mesh.position[j] += scale * delta[j];
            }
        }
        break;
    }
    ReleaseSRWLockShared(&shieldLock);
}

void applyShieldRocks(const GameplayFrame& frame)
{
    if (clientPropOrderPending())
        return;
    removeMissingReplicas(spawnedShieldRocks, frame.shieldRocks, frame.shieldRockCount);
    NLEntity* avatar = !hosting && followedAvatar == (clientOwner | playerLayer::guestJesse) ?
                       entityForID(followedAvatar) : nullptr;
    const auto* root = avatar ? entityTransform(avatar) : nullptr;
    const bool relative = root && !frame.abilityMotion[1].dead &&
                          root->teleportSequence == frame.abilityMotion[1].teleport &&
                          validPosition(frame.shieldOrigin[1]);
    ShieldView next[shieldRockLimit];
    unsigned count = 0;
    for (unsigned i = 0; i < frame.shieldRockCount; i++) {
        const auto& sample = frame.shieldRocks[i];
        if (!propOrActorID(sample.id) || (sample.archetype & (serverOwner | 0x3fff)) != 0x4D ||
            sample.heldBy > playerLimit || sample.pooled > 1 ||
            !validPosition(sample.position) || !validRotation(sample.rotation))
            continue;
        const uint64_t id = sample.id | clientOwner;
        NLEntity* rock = entityForID(id);
        if (!rock && sample.pooled && findObject(globalIDMap(), &sample.archetype))
            rock = spawnReplica(spawnedShieldRocks, id, sample.archetype);
        if (rock && rock->archetypeID == sample.archetype) {
            if (sample.pooled && (rock->hideReasons & 0x1000))
                callCoreMethod(0x126CE0, rock, false, 0x1000u, false);
            if (auto* collision = rockCollision(rock))
                callCoreMethod(0x11E790, collision);
            ShieldView& view = next[count++];
            view = {};
            view.id = id;
            view.relative = relative && sample.heldBy == 2;
            memcpy(view.to.position, sample.position, sizeof(sample.position));
            memcpy(view.to.rotation, sample.rotation, sizeof(sample.rotation));
            if (view.relative)
                for (unsigned j = 0; j < 3; j++)
                    view.to.position[j] -= frame.shieldOrigin[1][j];
            view.from = view.to;
        }
    }
    AcquireSRWLockExclusive(&shieldLock);
    const ULONGLONG now = GetTickCount64();
    bool changed = count != shieldViewCount;
    for (unsigned i = 0; i < count; i++) {
        ShieldView& view = next[i];
        for (unsigned j = 0; j < shieldViewCount; j++) {
            const ShieldView& old = shieldView[j];
            if (old.id == view.id) {
                interpolateShield(old, (now - shieldSampleTime) * 0.03f, view.from);
                if (old.relative != view.relative) {
                    const float* position = root ? root->world.position : shieldOrigin;
                    for (unsigned k = 0; k < 3; k++)
                        view.from.position[k] += old.relative ? position[k] : -position[k];
                }
                break;
            }
        }
        changed |= view.id != shieldView[i].id || view.relative != shieldView[i].relative ||
                   memcmp(&view.to, &shieldView[i].to, sizeof(view.to)) != 0;
    }
    if (changed) {
        memcpy(shieldView, next, count * sizeof(next[0]));
        shieldViewCount = count;
        shieldSampleTime = now;
    }
    if (relative)
        memcpy(shieldOrigin, frame.shieldOrigin[1], sizeof(shieldOrigin));
    ReleaseSRWLockExclusive(&shieldLock);
}

void resetEquipment(bool traveling)
{
    AcquireSRWLockExclusive(&shieldLock);
    shieldViewCount = 0;
    ReleaseSRWLockExclusive(&shieldLock);
    if (traveling)
        removeMissingReplicas(spawnedShieldRocks, (const ShieldRockPose*)nullptr, 0);
    else
        memset(spawnedShieldRocks, 0, sizeof(spawnedShieldRocks));
    memset(spawnedWeapons, 0, sizeof(spawnedWeapons));
    memset(animatedOwner, 0, sizeof(animatedOwner));
}

}
