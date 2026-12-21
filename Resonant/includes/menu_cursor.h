#pragma once

#include "input_trace.h"
#include <windows.h>
#include <commctrl.h>
#include <stdint.h>

using SetCursorPosition = BOOL (WINAPI *)(int32_t, int32_t);

// WindowInput_QueueKey keeps the two sides of each modifier separately.
// Only suppress an up if this menu also intercepted its physical down.
struct MenuKeys
{
    enum : uint8_t
    {
        rightShiftScan = 0x36
    };

    bool owned[256]{};

    bool consume(bool open, UINT message, WPARAM key, LPARAM flags)
    {
        if (key >= 256)
            return false;

        bool extended = (flags & (1u << 24)) != 0;

        if (key == VK_SHIFT)
            key = VK_LSHIFT + ((uint8_t)(flags >> 16) == rightShiftScan);

        if (key == VK_CONTROL)
            key = VK_LCONTROL + extended;

        if (key == VK_MENU)
            key = VK_LMENU + extended;

        if (message == WM_KEYUP || message == WM_SYSKEYUP)
        {
            bool captured = owned[key];
            owned[key] = false;
            return captured;
        }

        if (!(flags & (1u << 30)))
            owned[key] = open && message == WM_KEYDOWN;

        // Never take ownership of a key on a typematic repeat.
        return owned[key];
    }
};

// Both WM_INPUT and the legacy mouse messages report button edges. Keep the
// two streams independent so one release cannot consume the other's match.
struct MouseButtons
{
    enum : uint32_t
    {
        downMask = RI_MOUSE_BUTTON_1_DOWN | RI_MOUSE_BUTTON_2_DOWN | RI_MOUSE_BUTTON_3_DOWN | RI_MOUSE_BUTTON_4_DOWN |
            RI_MOUSE_BUTTON_5_DOWN
    };

    uint32_t menu{};

    static uint32_t held()
    {
        uint32_t mask = 0;

        if (GetAsyncKeyState(VK_LBUTTON) < 0)
            mask |= RI_MOUSE_BUTTON_1_DOWN;

        if (GetAsyncKeyState(VK_RBUTTON) < 0)
            mask |= RI_MOUSE_BUTTON_2_DOWN;

        if (GetAsyncKeyState(VK_MBUTTON) < 0)
            mask |= RI_MOUSE_BUTTON_3_DOWN;

        if (GetAsyncKeyState(VK_XBUTTON1) < 0)
            mask |= RI_MOUSE_BUTTON_4_DOWN;

        if (GetAsyncKeyState(VK_XBUTTON2) < 0)
            mask |= RI_MOUSE_BUTTON_5_DOWN;

        return mask;
    }

    bool consume(bool open, uint32_t flags)
    {
        uint32_t down = flags & downMask, up = (flags >> 1) & downMask;
        // A raw release can be queued behind F10 even when GetAsyncKeyState
        // already reads up. Unmatched releases always belong to the game.
        bool gameRelease = (up & ~menu & ~down) != 0, menuRelease = (up & menu) != 0;
        menu &= ~(down | up);

        if (open && !gameRelease)
            menu |= down & ~up;

        return !gameRelease && (open || (menuRelease && !down));
    }
};

// Windows moves this pointer independently of both Luau updates and Present.
// Only the HWND's thread changes the cursor handle or ShowCursor counter.
class MenuCursor
{
    volatile HWND target{};
    HCURSOR previous{};
    HCURSOR icon{};
    int32_t increments{};
    RECT clip{};
    POINT position{};
    bool restoreClip{};
    bool restorePosition{};
    enum : int64_t
    {
        noWarp = INT64_MIN
    };

    volatile int64_t lastWarp = noWarp;

    static bool confined(RECT& bounds)
    {
        int32_t left = GetSystemMetrics(SM_XVIRTUALSCREEN), top = GetSystemMetrics(SM_YVIRTUALSCREEN);
        RECT desktop{
            left, top, left + GetSystemMetrics(SM_CXVIRTUALSCREEN), top + GetSystemMetrics(SM_CYVIRTUALSCREEN)};

        return GetClipCursor(&bounds) && !EqualRect(&bounds, &desktop);
    }

    static LRESULT CALLBACK windowProc(
        HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data)
    {
        MenuCursor& self = *(MenuCursor*)data;

        // WM_SETCURSOR is sent directly, so the queued-message hook misses it.
        if (message == WM_SETCURSOR && LOWORD(lParam) == HTCLIENT)
        {
            SetCursor(self.icon);
            return TRUE;
        }

        if (message == WM_NCDESTROY || (message == WM_KILLFOCUS && !IsChild(hwnd, (HWND)wParam)) ||
            (message == WM_ACTIVATE && LOWORD(wParam) == WA_INACTIVE) || (message == WM_ACTIVATEAPP && !wParam))
        {
            self.reset();
            self.legacy = self.raw = {};
            self.keys = {};
        }

        return DefSubclassProc(hwnd, message, wParam, lParam);
    }

  public:
    MenuKeys keys;
    MouseButtons legacy;
    MouseButtons raw;

    HWND window()
    {
        return target;
    }

    // Called at Present even on a Lua page. Only inspect Win32 state here;
    // changing it must happen on the window thread.
    bool needsSync(HWND hwnd, HCURSOR expected)
    {
        if (GetForegroundWindow() != hwnd)
            return window() == hwnd;

        if (window() != hwnd)
            return true;

        CURSORINFO info{sizeof(info)};

        if (GetCursorInfo(&info))
        {
            if (!(info.flags & CURSOR_SHOWING) || !info.hCursor)
                return true;

            if (info.hCursor != expected)
            {
                RECT client{};

                if (GetClientRect(hwnd, &client) && ScreenToClient(hwnd, &info.ptScreenPos) &&
                    PtInRect(&client, info.ptScreenPos))
                    return true;
            }
        }

        RECT current{};
        return confined(current);
    }

    // The game can switch between relative and absolute modes while F10 is
    // open. On close honor the latest requested position, not a stale center.
    void deferWarp(POINT point)
    {
        int64_t packed;
        memcpy(&packed, &point, sizeof(point));
        InterlockedExchange64(&lastWarp, packed);
    }

    void show(HWND hwnd, HCURSOR cursor, bool verify = true)
    {
        bool entering = window() != hwnd;

        if (entering)
        {
            reset();
            previous = GetCursor();
            icon = cursor;
            InterlockedExchange64(&lastWarp, noWarp);
            target = hwnd;
            TD_TRACE(traceCursor = hwnd);
            TD_TRACE(traceNote("cursor+", GetCapture() == hwnd));
            SetWindowSubclass(hwnd, windowProc, 0, (DWORD_PTR)this);
        }

        HCURSOR current = GetCursor();

        if (!entering && current != icon && current != cursor)
        {
            // A game menu changed the underlying cursor while F10 was open.
            previous = current;
        }

        icon = cursor;

        if (current != icon)
            SetCursor(icon);

        if (!entering && !verify)
            return;

        // A queued ShowCursor(FALSE) may run after we acquired the cursor.
        // Match the thread's current counter, preserving the game's changes.
        int32_t count = ShowCursor(TRUE);
        increments++;

        for (int32_t i = 1; count < 0 && i < 64; i++)
        {
            count = ShowCursor(TRUE);
            increments++;
        }

        while (count > 0 && increments > 0)
        {
            count = ShowCursor(FALSE);
            increments--;
        }
    }

    void reset(bool restore = false)
    {
        HWND hwnd = target;
        target = nullptr;

        if (!hwnd)
            return;

        TD_TRACE(traceCursor = nullptr);

        if (restore)
            TD_TRACE(traceNote("cursor-restore", increments));
        else
            TD_TRACE(traceNote("cursor-release", increments));

        RemoveWindowSubclass(hwnd, windowProc, 0);

        while (increments > 0)
        {
            ShowCursor(FALSE);
            increments--;
        }

        if (GetCursor() == icon)
            SetCursor(previous);

        int64_t packed = InterlockedExchange64(&lastWarp, noWarp);

        if (restore && GetForegroundWindow() == hwnd)
        {
            if (packed != noWarp)
            {
                POINT warp;
                memcpy(&warp, &packed, sizeof(warp));
                SetCursorPos(warp.x, warp.y);
            }

            if (packed == noWarp && restorePosition)
                SetCursorPos(position.x, position.y);

            if (restoreClip)
                ClipCursor(&clip);
        }

        restoreClip = restorePosition = false;
    }

    void sync(HWND hwnd, bool open, HCURSOR cursor, bool verify)
    {
        if (!open || GetForegroundWindow() != hwnd)
        {
            reset(!open && window() == hwnd);
            return;
        }

        bool entering = window() != hwnd;

        if (entering)
        {
            reset();
            restoreClip = confined(clip) && ClipCursor(nullptr);
            CURSORINFO info{sizeof(info)};
            restorePosition =
                GetCursorPos(&position) &&
                (GetCapture() || restoreClip || (GetCursorInfo(&info) && !(info.flags & CURSOR_SHOWING)));
        }

        if (!entering && verify)
        {
            RECT current{};

            if (confined(current) && ClipCursor(nullptr))
            {
                clip = current;
                restoreClip = true;
            }
        }

        // Capture routes drag releases to the game's HWND; it doesn't confine
        // the cursor. Only the engine should acquire or release that capture.
        show(hwnd, cursor, verify);
    }
};
