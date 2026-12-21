#include "main.h"
#include "luau.h"
#include "world_internal.h"
#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>

#include <safetyhook.hpp>

SafetyHookInline g_formatCoreHook{};
SafetyHookInline g_parameterBoolHook{};
SafetyHookInline nl_timeline_play_cineHook{};
SafetyHookInline nl_timeline_stopHook{};
static SafetyHookInline cinematicApplyEventHook{};

SafetyHookMid QuestActiveTreeAddMidHook;
SafetyHookMid QuestActiveTreeRemoveMidHook;

#ifdef RESONANT_TRACE_FORMATS
static void Log(char* fmt, ...)
{
    char buf[4096];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    OutputDebugStringA(buf);
}

static char* g_filterPatterns[] = {
    "mboit",
    "%s%S%s",
    "0x%016llX",
    "(%.1fms",
    "(off)",
    "Heightfield ",
    "Filter %i/%i",
    "transparents",
    "%hu",
};

static bool ShouldFilter(char* fmt)
{
    for (uint32_t i = 0; i < _countof(g_filterPatterns); i++)
        if (strstr(fmt, g_filterPatterns[i]))
            return true;

    return false;
}
#endif

int32_t Hook_FormatCore(char* Buffer, size_t BufferCount, char* Format, va_list ArgList)
{
#ifdef RESONANT_TRACE_FORMATS
    if (Format && !ShouldFilter(Format))
    {
        char expanded[2048];
        va_list copy;
        va_copy(copy, ArgList);
        vsnprintf(expanded, sizeof(expanded), Format, copy);
        va_end(copy);
        Log("[fmt] '%s' => '%s'\n", Format, expanded);
    }
#endif
    FormatCore original = (FormatCore)g_formatCoreHook.trampoline().address();
    return original(Buffer, BufferCount, Format, ArgList);
}

int64_t __fastcall Hook_ParameterBool(int64_t a1, int64_t a2, int64_t a3, int64_t a4, int64_t a5, char a6, int64_t a7)
{
    char* boolName = nullptr;

    if (a2)
        boolName = *(char**)a2;

    if (boolName && (strcmp(boolName, "testingmode") == 0 || strcmp(boolName, "mempatterns") == 0 ||
                        strcmp(boolName, "showasserts") == 0 || strcmp(boolName, "experimentalparticles") == 0 ||
                        strcmp(boolName, "luaerrors") == 0))
    {
        a6 = 1;
        a7 = 1;
    }

    ParameterBool original = (ParameterBool)g_parameterBoolHook.trampoline().address();
    return original(a1, a2, a3, a4, a5, a6, a7);
}

static void traceQuest(SafetyHookContext* context, char* action)
{
    QuestEntry* quest = (QuestEntry*)context->rdi;
    uint64_t* entities = (uint64_t*)(context->r15 + groupEntitiesOffset);
    printf("quest %s id=%08X state=%u flags=%04X entity=%016llX\n", action, quest->id, quest->state,
        (uint32_t)quest->flags, entities[context->rsi]);
}

void QuestActiveTreeAddMid(SafetyHookContext* context)
{
    traceQuest(context, "add");
}

void QuestActiveTreeRemoveMid(SafetyHookContext* context)
{
    traceQuest(context, "remove");
}

int32_t __fastcall nl_timeline_play_cine(Lua* luaState)
{
    uint64_t base = (uintptr_t)GetModuleHandleW(nullptr);

    CheckLiveEntity checkLiveEntity = (CheckLiveEntity)(base + checkLiveEntityRva);
    FindGlobalID findGlobalID = (FindGlobalID)(base + findGlobalIDRva);

    uint64_t handle = 0;
    checkLiveEntity(&handle, luaState, 1);

    uint32_t slot = (uint32_t)handle;
    WorldData* world = luaState->context->world;

    if (world->locations[slot].group != UINT16_MAX)
    {
        uint64_t* id = findGlobalID(&world, slot);

        if (id)
            printf("play_cine: timeline GlobalID=0x%016llX\n", *id);
    }

    PlayCinematic original = (PlayCinematic)nl_timeline_play_cineHook.trampoline().address();
    return original(luaState);
}

[[maybe_unused]] static uintptr_t __fastcall TraceCinematicEvent(
    uint8_t* control, void* dialogueCommands, uint8_t* actions)
{
    ApplyCinematicEvent original = (ApplyCinematicEvent)cinematicApplyEventHook.trampoline().address();
    return original(control, dialogueCommands, actions);
}

void InstallParameterBoolHook()
{
    uintptr_t imageBase = (uintptr_t)GetModuleHandleA(nullptr);

    void* format = (void*)(imageBase + formatCoreRva);
    void* parameter = (void*)(imageBase + parameterBoolRva);

    if (memcmp(format, formatCoreSignature, sizeof(formatCoreSignature)) ||
        memcmp(parameter, parameterBoolSignature, sizeof(parameterBoolSignature)))
    {
        OutputDebugStringA("[Resonant] Original parameter hook sites did not match.\n");
        return;
    }

    g_parameterBoolHook = safetyhook::create_inline(parameter, &Hook_ParameterBool, SafetyHookInline::StartDisabled);
    g_formatCoreHook = safetyhook::create_inline(format, &Hook_FormatCore, SafetyHookInline::StartDisabled);

    if (!g_parameterBoolHook || !g_parameterBoolHook.enable())
        OutputDebugStringA("[Resonant] Could not enable the parameter hook.\n");

    if (!g_formatCoreHook || !g_formatCoreHook.enable())
        OutputDebugStringA("[Resonant] Could not enable the formatting hook.\n");

    /*
  nl_timeline_play_cineHook = safetyhook::create_inline((void*)(imageBase + playCineRva),
  (void*)&nl_timeline_play_cine);

  nl_timeline_stopHook = safetyhook::create_inline((void*)(imageBase + stopTimelineRva),
  (void*)&nl_timeline_play_cine); cinematicApplyEventHook = safetyhook::create_inline((void*)(imageBase +
  applyCinematicRva), (void*)&TraceCinematicEvent);

  // quest stuff
  QuestActiveTreeAddMidHook = safetyhook::create_mid((void*)(imageBase + addQuestRva),
  (safetyhook::MidHookFn)&QuestActiveTreeAddMid); QuestActiveTreeRemoveMidHook =
  safetyhook::create_mid((void*)(imageBase + removeQuestRva),
  (safetyhook::MidHookFn)&QuestActiveTreeRemoveMid);
  */
}
