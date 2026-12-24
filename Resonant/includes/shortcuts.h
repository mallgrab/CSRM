#pragma once

#include "world.h"
#include <windows.h>

struct ModState;

struct Shortcuts
{
    enum Action
    {
        tools, page, hidden, triggers, filter, details, range, sort, previous, next, automatic, bookmark, saved, loads,
        collision, radius, spawns, fight, speedometer, noclip,
        save1, save2, save3, save4, load1, load2, load3, load4, count
    };

    enum
    {
        wheelUp = 256,
        wheelDown,
        ctrl = 1 << 9,
        alt = 1 << 10,
        shift = 1 << 11
    };

    int32_t keys[count];
    bool disabled{};
    bool typing{};
    int32_t editing{count};
    Label warning;
    int32_t wheel{};
    int32_t wheelMods{};
    bool captured[256]{};
    char file[MAX_PATH]{};

    Shortcuts();
    void reset();
    void load(char* path);
    void save();
    void controls();
    Label hint(int32_t action);
    bool handle(ModState& state, MSG& message, int32_t modifiers);
};
