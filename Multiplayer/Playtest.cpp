#include "MultiplayerInternal.h"
#include <math.h>

namespace lan {

int latencyMs;
PresentFrame present;
LONGLONG frameTicks;

static HANDLE frameTimer;
static LARGE_INTEGER counterFrequency;

constexpr size_t renderHudSlot = 0xCDD700;

bool validateHeadlessRendering(HMODULE renderer)
{
    return renderer &&
        at<FARPROC>(renderWorldSlot) == GetProcAddress(renderer, "?renderWorld@RendererInterfaceWrapper@rend@@QEAAXAEBVView@m@@AEAVSpaceInterfaceWrapper@2@PEAVSunLightWrapper@2@1_N@Z") &&
        at<FARPROC>(renderHudSlot) == GetProcAddress(renderer, "?renderHUD@RendererInterfaceWrapper@rend@@QEAAXXZ") &&
        at<FARPROC>(renderVideoSlot) == GetProcAddress(renderer, "?renderWorldVideoOnly@RendererInterfaceWrapper@rend@@QEAAXM@Z");
}

static void skipWorldDraw(void*, const void*, void*, void*, void*, bool) {}
static void skipHudDraw(void*) {}
static void skipVideoDraw(void*, float) {}

void disableFrameRendering()
{
    // Keep frame bookkeeping, UI updates, streaming and the replay begin hook.
    at<decltype(&skipWorldDraw)>(renderWorldSlot) = &skipWorldDraw;
    at<decltype(&skipHudDraw)>(renderHudSlot) = &skipHudDraw;
    at<decltype(&skipVideoDraw)>(renderVideoSlot) = &skipVideoDraw;
}

void configureFrameCap(double fps)
{
    if (fps) {
        present = (PresentFrame)GetProcAddress(GetModuleHandleW(L"renderer_rmdwin7_f.dll"), "?present@RendererInterfaceWrapper@rend@@QEAAXXZ");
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
    if (headless) {
        void* window = at<void* (*)()>(0xCDC120)();
        if (window) {
            HWND hwnd = at<HWND (*)(const void*)>(0xCDBBF8)(window);
            if (IsWindowVisible(hwnd))
                ShowWindow(hwnd, SW_HIDE);
        }
    } else {
        present(renderer);
    }
}

void connectDelayedClient(NLNetworkClient* client)
{
    ((ConnectClient)(netImage + networkClientConnect))(client);
    // Connecting creates the client's packet simulator; setting it earlier has no effect.
    ((void (*)(void*, float))(netImage + 0x53670))(client->connection, (float)latencyMs);
}

void startDelayedServer(NLNetworkServer* server, unsigned updateRate)
{
    *(int*)((Byte*)server + 968) = latencyMs;
    ((StartServer)(netImage + networkServerStart))(server, updateRate);
}

}
