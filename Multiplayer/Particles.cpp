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

void queueClientMessage(NLMultiplayerClient* client, ClientMessage* event)
{
    const char* name = event->name;
    if ((!strncmp(name, "Play", 4) || !strncmp(name, "Stop", 4) || !strncmp(name, "Kill", 4)) &&
        strstr(name, "ParticleSystem") && (event->owner & 0x3fff) == 0x9C) {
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
