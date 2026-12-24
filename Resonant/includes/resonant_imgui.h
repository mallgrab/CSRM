#pragma once

#include "overlay.h"
#include "panels.h"
#include "shortcuts.h"
#include "player.h"
#include "input_trace.h"
#include <windows.h>
#include "sync.h"

// Each stream has a single producer. Under ModState::mutex, reserve a buffer
// other than the published one or the one the current Present is reading.
struct PanelBuffers
{
    PanelFrame frames[3];
    PanelFrame* latest{};
    PanelFrame* reading{};

    PanelFrame* writable()
    {
        for (uint32_t i = 0; i < 3; i++)
            if (&frames[i] != latest && &frames[i] != reading)
                return &frames[i];

        return nullptr;
    }
};

struct CollisionBuffers
{
    CollisionFrame frames[3];
    CollisionFrame* latest{};
    CollisionFrame* reading{};

    CollisionFrame* writable()
    {
        for (uint32_t i = 0; i < 3; i++)
            if (&frames[i] != latest && &frames[i] != reading)
                return &frames[i];

        return nullptr;
    }
};

struct SnapshotBuffers
{
    Snapshot frames[3];
    Snapshot* latest{};
    Snapshot* reading{};

    Snapshot* writable()
    {
        for (uint32_t i = 0; i < 3; i++)
            if (&frames[i] != latest && &frames[i] != reading)
                return &frames[i];

        return nullptr;
    }

    Snapshot* read(Address world)
    {
        reading = nullptr;

        if (world && latest && latest->world == world)
            reading = latest;

        return reading;
    }

    Survey* survey()
    {
        if (reading && reading->survey.world)
            return &reading->survey;

        return nullptr;
    }
};

struct ModState
{
    SRWLOCK mutex{};
    Options options;
    Shortcuts shortcuts;
    HWND window{};
    uint32_t width{};
    uint32_t height{};
    // Transitions and panel publication use mutex. The window and warp hooks
    // only need to know whether a frame of this opening actually made it out.
    uint64_t toolsEpoch{}; // odd = requested, even = closed
    volatile bool toolsVisible{};
    PanelBuffers panels;
    TriggerSummary triggerSummary;
    BrowseQueue browse;
    PlayerQueue player;
    WarpRequest warp;
    PlayerStats stats;
    SnapshotBuffers snapshots;
    CollisionBuffers collision;
    bool noclip{};
    bool resetPlayer{};
    bool nativeJump{};
    Label notice;
    uint64_t noticeUntil{};

    bool toolsOpen()
    {
        return (toolsEpoch & 1) != 0;
    }

    void toggleTools()
    {
        shortcuts.editing = Shortcuts::count;
        shortcuts.typing = false;
        toolsVisible = false;
        toolsEpoch++;

        if (toolsOpen())
            TD_TRACE(traceNote("request-open", toolsEpoch));
        else
            TD_TRACE(traceNote("close", toolsEpoch));

        panels.latest = nullptr;
    }

    void closeTools()
    {
        if (!toolsOpen())
            return;

        toggleTools();

        if (window)
            PostMessageW(window, WM_NULL, 0, 0);
    }

    void presentedTools(uint64_t epoch)
    {
        if (toolsEpoch != epoch || !toolsOpen() || toolsVisible)
        {
            TD_TRACE(traceNote("late-present", epoch));
            return;
        }

        toolsVisible = true;
        TD_TRACE(traceNote("visible", epoch));

        if (window)
            PostMessageW(window, WM_NULL, 0, 0);
    }

    void notify(Label& text)
    {
        notice = text;
        noticeUntil = GetTickCount64() + 2000;
    }
};

inline ModState mod;

bool InstallResonantImGui(Layout& layout);
void PresentResonantTools(HWND window, uint32_t width, uint32_t height);
