#include "MultiplayerInternal.h"
#include <math.h>

namespace lan {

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

    for (uint32_t i = 0; i < entity->components.count; i++) {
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

bool validPosition(const float* p)
{
    return fabsf(p[0]) < 100000 && fabsf(p[1]) < 100000 && fabsf(p[2]) < 100000;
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

}
