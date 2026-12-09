#include "MultiplayerInternal.h"
#include <math.h>

namespace lan {

int latencyMs;
void (*present)(void* renderer);
LONGLONG frameTicks;

static HANDLE frameTimer;
static LARGE_INTEGER counterFrequency;

void configureFrameCap(double fps)
{
    if (fps) {
        present = (decltype(present))GetProcAddress(GetModuleHandleW(L"renderer_rmdwin7_f.dll"), "?present@RendererInterfaceWrapper@rend@@QEAAXXZ");
        QueryPerformanceFrequency(&counterFrequency);
        frameTicks = (LONGLONG)ceil(counterFrequency.QuadPart / fps);
        frameTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_MODIFY_STATE | SYNCHRONIZE);
    }
}

void closeFrameCap()
{
    if (frameTimer)
        CloseHandle(frameTimer);
}

void presentCappedFrame(void* renderer)
{
    static LONGLONG previous;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    while (previous && now.QuadPart - previous < frameTicks) {
        LONGLONG remaining = frameTicks - (now.QuadPart - previous);
        LARGE_INTEGER due;
        due.QuadPart = -(remaining * 10000000 / counterFrequency.QuadPart + 1);

        if (!frameTimer || !SetWaitableTimer(frameTimer, &due, 0, nullptr, nullptr, FALSE) ||
            WaitForSingleObject(frameTimer, INFINITE) != WAIT_OBJECT_0)
            Sleep((DWORD)((-due.QuadPart + 9999) / 10000));

        QueryPerformanceCounter(&now);
    }

    previous = now.QuadPart;
    present(renderer);
}

void connectDelayedClient(NLNetworkClient* client)
{
    ((decltype(&connectDelayedClient))(netImage + networkClientConnect))(client);
    // Connecting creates the client's packet simulator; setting it earlier has no effect.
    ((void (*)(void*, float))(netImage + 0x53670))(client->connection, (float)latencyMs);
}

void startDelayedServer(NLNetworkServer* server, unsigned updateRate)
{
    *(int*)((Byte*)server + 968) = latencyMs;
    ((decltype(&startDelayedServer))(netImage + networkServerStart))(server, updateRate);
}

}
