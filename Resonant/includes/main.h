#pragma once

#include <windows.h>
#include <stdarg.h>
#include <stdint.h>

struct Lua;
struct WorldData;

using FormatCore = int32_t (*)(char*, size_t, char*, va_list);
using ParameterBool = int64_t (__fastcall *)(int64_t, int64_t, int64_t, int64_t, int64_t, char, int64_t);
using CheckLiveEntity = uint64_t* (*)(uint64_t* out, Lua* luaState, uint32_t arg);
using FindGlobalID = uint64_t* (*)(WorldData** world, uint32_t entitySlot);
using PlayCinematic = int32_t (__fastcall *)(Lua*);
using ApplyCinematicEvent = uintptr_t (__fastcall *)(uint8_t*, void*, uint8_t*);

// Original executable only, relative to the loaded image base.
enum OriginalEntry : uint32_t
{
    formatCoreRva = 0x3151480,
    parameterBoolRva = 0x32C4860,
    checkLiveEntityRva = 0x4684B0,
    findGlobalIDRva = 0x467400,
    playCineRva = 0x1A1BA70,
    stopTimelineRva = 0x1A1BC60,
    applyCinematicRva = 0x184A760,
    addQuestRva = 0x21E16CF,
    removeQuestRva = 0x21E175B,
};

inline uint8_t formatCoreSignature[] = {
    0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18};
inline uint8_t parameterBoolSignature[] = {
    0x40, 0x53, 0x48, 0x83, 0xEC, 0x50, 0xC4, 0xC1, 0x78, 0x10, 0x00, 0xC5, 0xF8, 0x10, 0x0A};

struct QuestEntry
{
    uint32_t id;
    uint32_t state;
    uint8_t padding[0x9C - 8];
    uint16_t flags;
};

void InstallParameterBoolHook();
DWORD WINAPI StartResonant(void*);