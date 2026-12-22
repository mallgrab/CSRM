#include "main.h"
#include "dxgi.h"
#include "gameplay.h"
#include "panels.h"
#include "resonant_imgui.h"
#include "runtime.h"

#include <safetyhook.hpp>

static Layout layout{};
static SafetyHookMid splashHook;
static uint8_t* skipSplash{};

static void skipIntro(SafetyHookContext&)
{
    // The startup worker can race the static option constructors. Set the
    // live value on the game thread immediately before the first comparison.
    *skipSplash = 1;
    TD_TRACE(traceNote("skip-splash"));
}

static bool pressed(int32_t key)
{
    static bool held[6]{};
    bool& wasDown = held[key - VK_F4];
    bool down = GetAsyncKeyState(key) < 0;
    bool edge = down && !wasDown;
    wasDown = down;
    return edge;
}

static void input(Options& options, HWND window)
{
    if (GetForegroundWindow() != window)
        return;

    if (pressed(VK_F4))
        options.page++;

    if (pressed(VK_F5))
        options.showHidden = !options.showHidden;

    if (pressed(VK_F6))
        options.enabled = !options.enabled;

    if (pressed(VK_F7))
    {
        options.filter = (options.filter + 1) % _countof(filters);
        options.page = 0;
    }

    if (pressed(VK_F8))
        options.details = !options.details;

    if (pressed(VK_F9))
        options.range = (options.range + 1) % _countof(ranges);
}

static void draw(Renderer& renderer, ID3D12CommandQueue* queue, ID3D12Resource* buffer, HWND window)
{
#ifdef TD_INPUT_LOG
    InterlockedIncrement(&tracePresents);
#endif
    static TriggerBrowser browser;
    static Address lastWorld{};
    uint64_t now = GetTickCount64();
    Options options;
    OverlayFrame frame;
    BrowseQueue commands;
    PanelFrame* panels = nullptr;
    Address world = layout.world();
    Snapshot* snapshot;
    bool open;
    uint64_t epoch;
    D3D12_RESOURCE_DESC desc = buffer->GetDesc();

    {
        ScopedLock lock(mod.mutex);

        if (mod.window != window)
        {
            TD_TRACE(traceNote("swap-window", (Address)window));
            mod.closeTools();
        }

        mod.window = window;
        mod.width = (uint32_t)desc.Width;
        mod.height = desc.Height;
        input(mod.options, window);
        options = mod.options;
        panels = mod.panels.reading = mod.panels.latest;
        snapshot = mod.snapshots.read(world);
        frame.survey = mod.snapshots.survey();
        frame.collision = mod.collision.reading = mod.collision.latest;
        frame.player = mod.stats;
        open = mod.toolsOpen();
        epoch = mod.toolsEpoch;

        if (snapshot && snapshot->hasTriggers)
        {
            commands.count = mod.browse.count;
            memcpy(commands.items, mod.browse.items, commands.count * sizeof(BrowseCommand));
            mod.browse.count = 0;
        }

        if (now < mod.noticeUntil)
            frame.notice = mod.notice;
    }

    if (!world || (lastWorld && world != lastWorld))
    {
        releaseFlight();
        lastWorld = world;

        Snapshot empty;
        Camera camera;
        commands.count = 0;

        TriggerSummary cleared = browser.update(empty, camera, options, 0, 0, commands).summary();
        ScopedLock lock(mod.mutex);

        if (mod.toolsOpen())
            TD_TRACE(traceNote("world-reset"));

        mod.closeTools();
        mod.triggerSummary = cleared;
        mod.collision.latest = nullptr;
        mod.snapshots.latest = nullptr;
        mod.stats = {};
        mod.warp = {};
        mod.player.count = 0;
        mod.browse.count = 0;
        mod.noclip = false;
        mod.resetPlayer = true;
        return;
    }

    lastWorld = world;

    if (!options.hud() && !open && !panels && !*frame.notice.text)
        return;

    // Project the last completed update with the camera for this Present.
    Camera camera;
    bool hasCamera = layout.camera(camera);

    if (frame.player.world != world)
        frame.player = {};

    if (!hasCamera)
        options.encounters = false;

    if (!snapshot || !snapshot->hasTriggers || !hasCamera)
        options.enabled = false;

    if (!hasCamera || (frame.collision && frame.collision->world != world))
        frame.collision = nullptr;

    if (options.enabled)
        frame.triggers = browser.update(*snapshot, camera, options, (float)desc.Width, (float)desc.Height, commands);

    if (open || *frame.triggers.notice.text)
    {
        ScopedLock lock(mod.mutex);

        if (options.enabled)
            mod.triggerSummary = frame.triggers.summary();
        else
            mod.triggerSummary.visible = 0;

        if (*frame.triggers.notice.text)
        {
            frame.notice = frame.triggers.notice;
            mod.notify(frame.notice);
        }
    }

    if (open)
    {
        PresentResonantTools(window, (uint32_t)desc.Width, desc.Height);
        ScopedLock lock(mod.mutex);
        panels = nullptr;

        if (mod.toolsEpoch == epoch)
            panels = mod.panels.reading = mod.panels.latest;
    }

    bool submitted = renderer.submit(queue, buffer, frame, camera, options, panels);

    if (renderer.failed())
    {
        TD_TRACE(traceNote("render-error"));
        ScopedLock lock(mod.mutex);
        mod.closeTools();
        return;
    }

    if (submitted && !mod.toolsVisible)
    {
        ScopedLock lock(mod.mutex);
        mod.presentedTools(epoch);
    }
}

static bool connectTools()
{
    if (!watchSwapChains(draw))
    {
        OutputDebugStringA("[Resonant] Could not initialize DXGI callbacks.\n");
        return false;
    }

    if (!InstallResonantImGui(layout))
    {
        OutputDebugStringA("[Resonant] Could not install update and input hooks.\n");
        return false;
    }

    return true;
}

DWORD WINAPI StartResonant(void*)
{
    HMODULE image = GetModuleHandleW(nullptr);
    Address base = (Address)image;
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)image;
    IMAGE_NT_HEADERS64* pe = (IMAGE_NT_HEADERS64*)(base + dos->e_lfanew);
    layout = identify(base, pe->OptionalHeader.SizeOfImage);

    if (!layout.build)
    {
        OutputDebugStringA("[Resonant] Unsupported game build.\n");
        return 0;
    }

    SplashSite site = splashSite(base, layout.build);

    if (site.check)
    {
        skipSplash = (uint8_t*)site.current;
        splashHook = safetyhook::create_mid((void*)site.check, skipIntro);
    }

    if (!splashHook)
        OutputDebugStringA("[Resonant] Startup splash check unavailable.\n");

    bool original = !strcmp(layout.build, "Original");

    if (original)
        InstallParameterBoolHook();

    bool ready = connectTools();

#if _DEBUG
    if (original && AllocConsole())
    {
        FILE* stream;
        freopen_s(&stream, "CONOUT$", "w", stdout);
        freopen_s(&stream, "CONOUT$", "w", stderr);
        freopen_s(&stream, "CONIN$", "r", stdin);
    }
#endif

    if (ready)
        TD_TRACE(traceRun(layout.build));

    return 0;
}
