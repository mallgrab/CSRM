#include "MultiplayerInternal.h"

namespace lan {

uint64_t spawnedWeapons[playerLimit];

void collectEquippedWeapon(EquippedWeapon& equipped, const NLGameInventory* inventory)
{
    if (inventory && inventory->equippedID) {
        NLEntity* weapon = entityForID(inventory->equippedID);

        if (weapon)
            equipped = {weapon->globalID & ~serverOwner, weapon->archetypeID};
    }
}

static bool loadedWeaponArchetype(uint64_t id)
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

}
