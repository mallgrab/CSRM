#pragma once

#include "menu_cursor.h"
#include "resonant_imgui.h"
#include <windowsx.h>

inline int32_t mouseButton(UINT msg, WPARAM wParam)
{
    switch (msg)
    {
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
    case WM_LBUTTONUP:
        return 0;
    case WM_RBUTTONDOWN:
    case WM_RBUTTONDBLCLK:
    case WM_RBUTTONUP:
        return 1;
    case WM_MBUTTONDOWN:
    case WM_MBUTTONDBLCLK:
    case WM_MBUTTONUP:
        return 2;
    case WM_XBUTTONDOWN:
    case WM_XBUTTONDBLCLK:
    case WM_XBUTTONUP:
        if (GET_XBUTTON_WPARAM(wParam) == XBUTTON1)
            return 3;

        return 4;
    default:
        return -1;
    }
}

inline bool buttonUp(UINT msg)
{
    return msg == WM_LBUTTONUP || msg == WM_RBUTTONUP || msg == WM_MBUTTONUP || msg == WM_XBUTTONUP;
}

// The HWND thread routes each message once. Present and Lua drain complete
// batches, including a reset on a new opening or a return from Alt+Tab.
class MenuInput
{
  public:
    using RawReader = UINT (WINAPI *)(HRAWINPUT, UINT, void*, UINT*, UINT);

    explicit MenuInput(RawReader reader = &GetRawInputData) : readRaw(reader)
    {
    }

    struct Event
    {
        UINT msg;
        WPARAM wParam;
        LPARAM lParam;
    };

    struct Batch
    {
        Event events[4096];
        uint32_t count{};
        bool reset{};
    };

    MenuCursor cursor;

    // Called with the state mutex held. F10 can arrive as either a regular
    // or a system key. Always eat both edges, including Windows key repeats.
    static bool toggleKey(ModState& state, MSG& message)
    {
        if (message.wParam != VK_F10)
            return false;

        if (message.message == WM_KEYUP || message.message == WM_SYSKEYUP)
            return true;

        if (message.message != WM_KEYDOWN && message.message != WM_SYSKEYDOWN)
            return false;

        if (!(message.lParam & (1u << 30)))
            state.toggleTools();

        return true;
    }

    void sync(HWND owner, bool visible, HCURSOR icon, bool verify)
    {
        HWND previous = cursor.window();
        cursor.sync(owner, visible, icon, verify);

        if (cursor.window() != previous)
        {
            ScopedLock lock(mutex);

            Batch& pending = batches[writing];
            pending.count = 0;
            pending.reset = true;
        }
    }

    // Called from WH_GETMESSAGE on the recipient's thread. HRAWINPUT belongs
    // to Windows until DispatchMessage finishes. Replacing WM_INPUT with
    // WM_NULL here leaks one USER handle per packet, even with DefWindowProc.
    void watchRaw(HWND window)
    {
        if (window == rawWindow)
            return;

        if (rawWindow)
            RemoveWindowSubclass(rawWindow, rawProc, 0);

        rawWindow = nullptr;

        if (!window)
            return;

        if (SetWindowSubclass(window, rawProc, 0, (DWORD_PTR)this))
            rawWindow = window;
        else
            TD_TRACE(traceNote("raw-subclass-error", GetLastError()));
    }

    bool consume(MSG& message, bool open)
    {
        if (message.message == WM_INPUT)
        {
            if (open || cursor.raw.menu)
                watchRaw(message.hwnd);

            return false; // DispatchMessage must see the original WM_INPUT.
        }

        if (int32_t button = mouseButton(message.message, message.wParam); button >= 0)
        {
            uint32_t edge = 1u << (button * 2 + buttonUp(message.message));

            if (!cursor.legacy.consume(open, edge))
                return false;
        }
        else
        {
            switch (message.message)
            {
            case WM_MOUSEMOVE:
                return open;
            case WM_KEYDOWN:
            case WM_KEYUP:
            case WM_SYSKEYDOWN:
            case WM_SYSKEYUP:
                if (!cursor.keys.consume(open, message.message, message.wParam, message.lParam))
                    return false;

                if (open && message.message == WM_KEYDOWN)
                    TranslateMessage(&message);
                break;
            case WM_CHAR:
            case WM_MOUSEWHEEL:
            case WM_MOUSEHWHEEL:
                if (!open)
                    return false;
                break;
            default:
                return false;
            }
        }

        if (open)
        {
            ScopedLock lock(mutex);

            Batch& pending = batches[writing];

            if (pending.count < _countof(pending.events))
                pending.events[pending.count++] = {message.message, message.wParam, message.lParam};
        }

        return true;
    }

    bool consumeRawMouse(RAWMOUSE& mouse, bool open)
    {
        if (!cursor.raw.consume(open, mouse.usButtonFlags))
            return false;

        // A release can share a packet with the first camera movement after close.
        return open ||
               (!mouse.lLastX && !mouse.lLastY && !(mouse.usButtonFlags & (RI_MOUSE_WHEEL | RI_MOUSE_HWHEEL)));
    }

    // The GUI lock serializes consumers. Keep the current batch valid until the next take.
    Batch& take()
    {
        ScopedLock lock(mutex);

        Batch& ready = batches[writing];
        writing ^= 1;
        batches[writing].count = 0;
        batches[writing].reset = false;
        return ready;
    }

  private:
    SRWLOCK mutex{};
    Batch batches[2];
    uint32_t writing{};
    HWND rawWindow{};
    RawReader readRaw;

    bool rawMouse(LPARAM handle, bool open)
    {
        if (!open && !cursor.raw.menu)
            return false;

        RAWINPUT packet{};
        UINT bytes = sizeof(packet);

        if (readRaw((HRAWINPUT)handle, RID_INPUT, &packet, &bytes, sizeof(RAWINPUTHEADER)) == (UINT)-1 ||
            packet.header.dwType != RIM_TYPEMOUSE)
            return false;

        return consumeRawMouse(packet.data.mouse, open);
    }

    static LRESULT CALLBACK rawProc(
        HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
    {
        MenuInput& self = *(MenuInput*)data;

        if (message == WM_NCDESTROY)
        {
            RemoveWindowSubclass(hwnd, rawProc, id);

            if (self.rawWindow == hwnd)
                self.rawWindow = nullptr;
        }

        if (message == WM_INPUT && self.rawWindow == hwnd)
        {
            HWND owner = self.cursor.window();
            bool open = mod.toolsVisible && owner && (hwnd == owner || IsChild(owner, hwnd));

            if (self.rawMouse(lParam, open))
            {
                TD_TRACE(traceBlocked(WM_INPUT));

                // Skip only the game's mouse handler. Let the normal Windows
                // dispatch path clean up the foreground packet exactly once.
                if (GET_RAWINPUT_CODE_WPARAM(wParam) == RIM_INPUT)
                    return DefWindowProcW(hwnd, message, wParam, lParam);

                return 0;
            }
        }

        return DefSubclassProc(hwnd, message, wParam, lParam);
    }
};
