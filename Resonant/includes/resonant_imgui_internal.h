#pragma once

#include "luau.h"
#include "world_internal.h"
#include <imgui.h>

using FindScriptComponent = ScriptComponent* (*)(WorldData**, uint32_t);

struct StyleVar
{
    char* name;
    ImGuiStyleVar id;
};

struct Binding
{
    char* name;
    LuaCallback function;
};

enum class TitlePart
{
    literal,
    entitySuffix,
    namePrefix,
    characterPrefix
};

struct PanelDefinition
{
    char* script;
    char* title;
    TitlePart part = TitlePart::literal;
};

struct PanelLabel
{
    uint64_t entity{};
    int32_t ref{};
    int32_t lastFrame{};
    Label title;
    bool worldState{};
};
