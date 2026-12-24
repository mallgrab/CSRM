#include "MultiplayerInternal.h"
#include <string.h>

namespace lan {

// MultiplayerMessageEvent produces this stack object before the client queues
// it by server time. Its embedded native message lives only through the call.
struct ClientMessage {
    uint64_t owner;
    float time;
    uint32_t padding;
    const char* name;
};

struct BulletHitEvent {
    Byte header[48];
    uint64_t target, body;
    float rotation[4], position[4];
};

void* buildBulletHitMessage(const BulletHitEvent* event, void* message)
{
    // The impact is relative to the struck object. The native decoder
    // rejects the unowned IDs on the wire and loses both instance handles.
    BulletHitEvent local = *event;
    if ((local.target & 0x3fff) == 0x9C)
        local.target = (local.target & ~serverOwner) | clientOwner;
    if ((local.body & 0x3fff) == 0x9C)
        local.body = (local.body & ~serverOwner) | clientOwner;
    return ((decltype(&buildBulletHitMessage))(image + 0x437030))(&local, message);
}

static std::atomic<ULONGLONG> predictedMeleeLight;

float collectMeleeLightIntensity()
{
    constexpr uint64_t id = 0x199598CA67C30033; // VFX_Light_Telekinetic_Melee
    const auto* name = (const char* const*)findObject(globalIDMap(), &id);
    if (!name)
        return 0;
    const auto type = ((unsigned (*)())(image + 0x3CC2A0))();
    void* variables = ((void* (*)(int, unsigned))(image + 0x34C9E0))(2, type);
    float intensity = 0;
    if (variables)
        callStateMethod(0x3CCEE0, (Byte*)variables, *name, &intensity);
    return intensity;
}

void markPredictedMeleeLight()
{
    predictedMeleeLight = GetTickCount64();
}

void queueClientMessage(NLMultiplayerClient* client, ClientMessage* event)
{
    const char* name = event->name;
    if (!hosting && (event->owner | clientOwner) == (clientOwner | playerLayer::guestJesse) &&
        GetTickCount64() - predictedMeleeLight.load() < 350 &&
        (!strcmp(name, "MakePointLightWithIntensityFromGlobalFloat") || !strcmp(name, "SetPointLightOffset")) &&
        *(const uint32_t*)((const Byte*)&event->name + 308) == meleeLightName)
        return; // The same native light was already started on the owning impact.

    bool particle = (!strncmp(name, "Play", 4) || !strncmp(name, "Stop", 4) || !strncmp(name, "Kill", 4)) &&
                    strstr(name, "ParticleSystem");
    if ((particle || !strcmp(name, "PlayMaterialDependentEffectForBulletHit")) && (event->owner & 0x3fff) == 0x9C) {
        NLEntity* owner = entityForID((event->owner & ~serverOwner) | clientOwner);
        if (owner && instantiated(owner)) {
            // The interpolation queue drops late messages, skips predicted
            // owners, and calls the MessageReceiver slot on an unadjusted
            // entity pointer. Use the client-side visual dispatcher directly.
            callStateMethod(0x13DDE0, &event->name, owner);
            return;
        }
    }
    callStateMethod(0x431E50, client, event);
}
}
