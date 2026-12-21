#include "input_trace.h"
#include "resonant_imgui.h"

#include <commctrl.h>
#include <share.h>

static TraceFlow keys, buttons, moves, raw;
static volatile HWND observed{};

static TraceFlow* flow(UINT message)
{
    switch (message)
    {
    case WM_KEYDOWN:
    case WM_KEYUP:
    case WM_SYSKEYDOWN:
    case WM_SYSKEYUP:
        return &keys;
    case WM_INPUT:
        return &raw;
    case WM_MOUSEMOVE:
        return &moves;
    default:
        if (message >= WM_LBUTTONDOWN && message <= WM_MOUSELAST)
            return &buttons;

        return nullptr;
    }
}

static TraceEvents pending;
static SRWLOCK eventMutex{};

// DispatchMessage bypasses WH_CALLWNDPROC for queued input. Observe the actual
// game HWND to count both dispatched input and sent focus/capture notifications.
static LRESULT CALLBACK dispatched(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR)
{
    if (window == observed)
    {
        if (TraceFlow* counts = flow(message))
            InterlockedIncrement(&counts->dispatched);

        switch (message)
        {
        case WM_SETFOCUS:
            traceNote("focus+");
            break;
        case WM_KILLFOCUS:
            traceNote("focus-");
            break;
        case WM_ACTIVATEAPP:
            traceNote("activate", wParam);
            break;
        case WM_CAPTURECHANGED:
            traceNote("capture-changed", lParam == (LPARAM)window);
            break;
        case WM_CANCELMODE:
            traceNote("cancel-mode");
            break;
        case WM_ENTERMENULOOP:
            traceNote("system-menu+");
            break;
        case WM_EXITMENULOOP:
            traceNote("system-menu-");
            break;
        case WM_SYSCOMMAND:
            traceNote("system-command", wParam & systemCommandMask);
            break;
        case WM_NCDESTROY:
            traceNote("destroy");
            observed = nullptr;
            break;
        }
    }

    if (message == WM_NCDESTROY)
        RemoveWindowSubclass(window, dispatched, id);

    return DefSubclassProc(window, message, wParam, lParam);
}

void traceIncoming(UINT message)
{
    if (TraceFlow* counts = flow(message))
        InterlockedIncrement(&counts->incoming);
}

void traceBlocked(UINT message)
{
    if (TraceFlow* counts = flow(message))
        InterlockedIncrement(&counts->blocked);
}

void traceNote(char* event, uint64_t value)
{
    ScopedLock lock(eventMutex);

    if (pending.size < _countof(pending.items))
    {
        pending.items[pending.size] = {(int64_t)GetTickCount64(), GetCurrentThreadId(), event, value};
        pending.size++;
    }
    else
        pending.dropped++;
}

void traceWatch(HWND window)
{
    HWND previous = observed;

    if (previous == window)
        return;

    if (previous && GetWindowThreadProcessId(previous, nullptr) == GetCurrentThreadId())
        RemoveWindowSubclass(previous, dispatched, 1);

    observed = window;

    if (window)
    {
        bool ok = SetWindowSubclass(window, dispatched, 1, 0) != FALSE;

        if (ok)
            traceNote("dispatch-hook", GetCurrentThreadId());
        else
            traceNote("dispatch-error", GetLastError());
    }
}

static void printFlow(FILE* output, char* name, TraceFlow& counts)
{
    fprintf(output, " %s=%u/%u/%u", name, (uint32_t)InterlockedExchange(&counts.incoming, 0),
        (uint32_t)InterlockedExchange(&counts.blocked, 0), (uint32_t)InterlockedExchange(&counts.dispatched, 0));
}

void traceSample(FILE* output)
{
    TraceEvents batch;

    {
        ScopedLock lock(eventMutex);
        batch = pending;
        pending.size = pending.dropped = 0;
    }

    for (uint32_t i = 0; i < batch.size; i++)
    {
        TraceEvent& event = batch.items[i];
        fprintf(output, "%lld tid=%lu %s %llu\n", event.ms, event.thread, event.name, event.value);
    }

    if (batch.dropped)
        fprintf(output, "dropped=%u\n", batch.dropped);

    // Keep reporting even if Present, the window pump or an engine lock stalls.
    HWND window = observed;
    DWORD thread = 0;

    if (window)
        thread = GetWindowThreadProcessId(window, nullptr);

    GUITHREADINFO ui{sizeof(ui)};
    bool valid = thread && GetGUIThreadInfo(thread, &ui);
    bool foreground = window && GetForegroundWindow() == window;
    CURSORINFO pointer{sizeof(pointer)};
    RECT clip{};
    int32_t showing = -1;

    if (foreground && GetCursorInfo(&pointer))
        showing = !!(pointer.flags & CURSOR_SHOWING);

    int32_t capture = 0;

    if (ui.hwndCapture)
        capture = 1 + (ui.hwndCapture != window);

    if (foreground)
        GetClipCursor(&clip);

    SYSTEMTIME time;
    GetLocalTime(&time);
    fprintf(output, "%02u:%02u:%02u.%03u %lld user=%lu peak=%lu present=%u tick=%u snapshots=%u ", time.wHour, time.wMinute,
        time.wSecond, time.wMilliseconds, (int64_t)GetTickCount64(),
        GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS),
        GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS_PEAK), (uint32_t)InterlockedExchange(&tracePresents, 0),
        (uint32_t)InterlockedExchange(&traceTicks, 0), (uint32_t)InterlockedExchange(&traceSnapshots, 0));

    if (TryAcquireSRWLockExclusive(&mod.mutex))
    {
        uint64_t epoch = mod.toolsEpoch;
        bool panel = mod.panels.latest != nullptr;
        bool flight = mod.noclip;
        bool player = mod.stats.hasPosition;
        float speed = mod.stats.speed.spatial;
        ReleaseSRWLockExclusive(&mod.mutex);

        fprintf(output, "epoch=%llu panel=%d flight=%d player=%d speed=%.2f ", epoch, panel, flight, player, speed);
    }
    else
        fputs("state=busy ", output);

    fprintf(output,
        "visible=%d owner=%d fg=%d gui=%d active=%d focus=%d capture=%d flags=%lx "
        "shown=%d clip=%ldx%ld warps=%u/%u",
        (int32_t)mod.toolsVisible, traceCursor != nullptr, foreground, valid, window && ui.hwndActive == window,
        window && ui.hwndFocus == window, capture, ui.flags, showing, clip.right - clip.left, clip.bottom - clip.top,
        (uint32_t)InterlockedExchange(&traceWarps, 0), (uint32_t)InterlockedExchange(&traceDeferred, 0));

    printFlow(output, "key", keys);
    printFlow(output, "button", buttons);
    printFlow(output, "move", moves);
    printFlow(output, "raw", raw);
    fputc('\n', output);
    fflush(output);
}

// Reuse the pinned DLL's startup worker. No disk I/O in input or render hooks.
void traceRun(char* build)
{
    FILE* file = _wfsopen(TD_INPUT_LOG, L"a", _SH_DENYNO);

    if (!file)
    {
        OutputDebugStringA("[Resonant] Cannot open input trace.\n");
        return;
    }

    SYSTEMTIME time;
    GetLocalTime(&time);
    fprintf(file, "\n=== %04u-%02u-%02u pid=%lu build=%s input=queued/blocked/dispatched warps=passed/deferred ===\n",
        time.wYear, time.wMonth, time.wDay, GetCurrentProcessId(), build);

    do
    {
        traceSample(file);
        Sleep(500);
    } while (!ferror(file));
    fclose(file);
}
