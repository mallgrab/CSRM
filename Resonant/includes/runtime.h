#pragma once

#include "world.h"
#include "luau.h"
#include <string.h>

struct SplashSite
{
    Address check;
    Address current;
};

struct Version
{
    char* name;
    uint32_t check;
    uint32_t current;
};

// Renderer_UsesMaterialDebugView loads the active MaterialID:Debug Mode index.
inline Address materialMode(Address base, char* build)
{
    static Version versions[] = {
        {"Original", 0x3048600, 0x5E77C58}, {"1.4.2", 0x3095D60, 0x5E744B8}, {"1.5.0", 0x3148590, 0x612BAE8}};

    for (uint32_t i = 0; i < _countof(versions); i++)
    {
        Version& version = versions[i];

        if (strcmp(version.name, build))
            continue;

        uint8_t* code = (uint8_t*)(base + version.check);

        if (memcmp(code, "\x48\x83\xEC\x28\x8B\x05", 6) || memcmp(code + 10, "\x85\xC0\x75\x05\xE8", 5))
            return 0;

        Address mode = (Address)(code + 10) + *(int32_t*)(code + 6);

        if (mode == base + version.current)
            return mode;
    }

    return 0;
}

// GameClass checks skipsplashscreen first, then the global skipvideos option,
// before loading splash/boot.tex. Verify the branch pair and the first operand.
inline SplashSite splashSite(Address base, char* build)
{
    static Version versions[] = {
        {"Original", 0x3D3626, 0x5C288B9}, {"1.4.2", 0x3EF916, 0x5C1E479}, {"1.5.0", 0x4133C6, 0x5EC8DB9}};

    for (uint32_t i = 0; i < _countof(versions); i++)
    {
        Version& version = versions[i];

        if (strcmp(version.name, build))
            continue;

        Address check = base + version.check;
        uint8_t* bytes = (uint8_t*)check;

        if (memcmp(bytes, "\x80\x3D", 2) || memcmp(bytes + 6, "\x00\x75\x1F\x80\x3D", 5) ||
            memcmp(bytes + 15, "\x00\x75\x16\x48\x8B\x15", 6))
            return {};

        int32_t displacement;
        memcpy(&displacement, bytes + 2, sizeof(displacement));

        if (check + 7 + displacement != base + version.current)
            return {};

        return SplashSite{check, base + version.current};
    }

    return {};
}

struct RuntimeSites
{
    char* build;
    uint32_t tick;
    uint32_t loader;
    uint32_t script;
    uint32_t vmDelta;
    uint32_t controller;
    uint32_t tickCall;
    uint32_t loaderCall;
    bool nativeJump{};
};

// Keep the VM ABI and the player-only collision branch independently gated.
// Relative call targets and opcode windows are from the three local IDBs.
inline RuntimeSites runtimeSites(Address base, char* build)
{
    static RuntimeSites versions[] = {{"Original", 0x19B4C44, 0x19FEAB0, 0x1A216F0, 0, 0x1B990CC, 0x55387, 0x12507D2},
        {"1.4.2", 0x19DB554, 0x1A253C0, 0x1A48000, 0x4AF80, 0x1BBFE5C, 0x55387, 0x1274E42},
        {"1.5.0", 0x1A36154, 0x1A80330, 0x1AA3290, 0xFCEF0, 0x1C1D6EC, 0x55A27, 0x12CBE42}};

    for (uint32_t i = 0; i < _countof(versions); i++)
    {
        RuntimeSites version = versions[i];

        if (strcmp(build, version.build))
            continue;

        if (memcmp((void*)(base + version.tick - 4), "\x48\x8B\x4D\x08\xE8", 5) != 0 ||
            *(uint32_t*)(base + version.tick + 1) != version.tickCall ||
            memcmp((void*)(base + version.tick + 5), "\x90\x49\x8B\xCE\xE8", 5) != 0 ||
            memcmp((void*)(base + version.loader), "\x48\x83\xEC\x28\x45\x33\xC0\x33\xD2\xE8", 10) != 0 ||
            *(uint32_t*)(base + version.loader + 10) != version.loaderCall ||
            memcmp((void*)(base + version.vmDelta + luaGetTopRva),
                "\x48\x8B\x51\x08\x48\xB8\xAB\xAA\xAA\xAA\xAA\xAA\xAA\x2A", 14) != 0 ||
            memcmp((void*)(base + version.vmDelta + luaToTaggedEntityRva),
                "\x48\x83\xEC\x28\x45\x8B\xD8\x4C\x8B\xD1\x85\xD2\x7E\x24", 14) != 0 ||
            memcmp((void*)(base + version.vmDelta + luaProtectedCallRva),
                "\x48\x89\x5C\x24\x08\x48\x89\x74\x24\x10\x57\x48\x83\xEC\x40\x45", 16) != 0 ||
            memcmp((void*)(base + version.script), "\x48\x89\x5C\x24\x08\x48\x89\x74\x24\x10\x57\x48\x83\xEC\x20",
                15) != 0)
            return {};

        // nl_player pushes a tag-1 entity using this exact VM entry point.
        version.nativeJump = memcmp((void*)(base + version.vmDelta + luaPushTaggedEntityRva),
                                 "\x48\x8B\x41\x08\x48\x89\x10\x44\x89\x40\x08\xC7\x40\x10"
                                 "\x02\x00\x00\x00\x48\x83\x41\x08\x18\xC3",
                                 24) == 0;

        if (memcmp((void*)(base + version.controller - 14),
                "\x48\x8B\x8C\x24\x00\x01\x00\x00\x42\x0F\xB6\x4C\x39\x1B"
                "\x43\x80\x7C\x6B\x01\x00\x0F\x85\x6D\x01\x00\x00\x84\xC9"
                "\x48\x8B\x8C\x24\xE0\x02\x00\x00\x0F\x84\x6D\x01\x00\x00",
                42) != 0)
            version.controller = 0;

        return version;
    }

    return {};
}
