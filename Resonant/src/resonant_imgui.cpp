// The Luau callbacks run on the engine tick. The completed F10 panel geometry
// is composited with the trigger display by the game's D3D12 presentation pass.
#include "resonant_imgui.h"
#include "gameplay.h"
#include "resonant_imgui_internal.h"
#include "renderer.h"
#include "menu_input.h"
#include "runtime.h"
#include "panels.h"
#include <windows.h>
#include <windowsx.h>
#include <safetyhook.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static Layout layout{};
static MaterialView material;
static FindScriptComponent findScript;
static HMODULE plugin;
static SafetyHookInline moduleHook;
static SafetyHookMid tickHook;
static thread_local bool drawingScript;
static thread_local bool inlineState;
static volatile float uiScale{1.0f};
static Label panelCategory;
static Label drawnPanelTitle;

static void assign(Lua* lua, char* keyName)
{
    vm.setField(lua, -2, keyName);
}

static void newTable(Lua* lua)
{
    vm.createTable(lua, 0, 0);
}

static void closure(Lua* lua, LuaCallback fn, char* name)
{
    vm.pushClosure(lua, fn, name, 0, nullptr);
}

static void fail(Lua* lua, char* why)
{
    vm.raiseError(lua, "%s", why);
}

static double num(Lua* lua, int32_t index, double fallback = 0)
{
    int32_t ok = 0;
    double value = vm.toNumber(lua, index, &ok);

    if (ok)
        return value;

    return fallback;
}

static int32_t integer(Lua* lua, int32_t index, int32_t def = 0)
{
    double value = num(lua, index, def);

    if (!isfinite(value))
        return def;

    return (int32_t)fmax((double)INT_MIN, fmin((double)INT_MAX, value));
}

static char* str(Lua* lua, int32_t index, char* def = "", size_t* len = nullptr)
{
    char* text = vm.toString(lua, index, len);

    if (text)
        return text;

    return def;
}

static ImVec2 xy(Lua* lua, int32_t index)
{
    float* point = vm.toVector(lua, index);

    if (!point)
        return {};

    return {point[0], point[1]};
}

static int32_t luaBoolean(Lua* lua, bool value)
{
    vm.pushBoolean(lua, value);
    return 1;
}

static int32_t vector2(Lua* lua, ImVec2 value)
{
    vm.pushVector(lua, value.x, value.y, 0, 0);
    return 1;
}

static int32_t edited(Lua* lua, double value, bool changed)
{
    luaNumber(lua, value);
    luaBoolean(lua, changed);
    return 2;
}

// The scripts use RRGGBBAA, not Dear ImGui's packed byte order.
static ImU32 color(Lua* lua, int32_t index)
{
    if (float* value = vm.toVector(lua, index))
        return ImGui::ColorConvertFloat4ToU32({value[0], value[1], value[2], value[3]});

    uint32_t rgba = vm.toUnsigned(lua, index, nullptr);
    return IM_COL32(rgba >> 24, (rgba >> 16) & 255, (rgba >> 8) & 255, rgba & 255);
}

static char* widgetFormat(Lua* lua, int32_t index, bool integral, char* def)
{
    char* fmt = str(lua, index, def);
    char* conversions = "fFeEgG";

    if (integral)
        conversions = "di";

    // ImGui uses printf for the current scalar. Only pass a matching conversion.
    bool conversion = false;

    for (char* cursor = fmt; *cursor; cursor++)
    {
        if (*cursor != '%')
            continue;

        cursor++;

        if (*cursor == '%')
            continue;

        if (conversion)
            return def;

        cursor += strspn(cursor, " +-#.0123456789");

        if (!*cursor || !strchr(conversions, *cursor))
            return def;

        conversion = true;
    }

    return fmt;
}

static void comboItem(char* text, char* current, char*& choice, bool& changed)
{
    bool selected = strcmp(text, current) == 0;

    if (ImGui::Selectable(text, selected))
    {
        choice = text;
        changed = true;
    }

    if (selected)
        ImGui::SetItemDefaultFocus();
}

static int32_t combo(Lua* lua)
{
    char* label = str(lua, 1);
    char* current = str(lua, 2);
    char* choice = current;
    bool changed = false;

    if (ImGui::BeginCombo(label, current))
    {
        if (vm.type(lua, 3) == luaTableType)
        {
            for (int32_t i = 1;; i++)
            {
                int32_t itemType = vm.getArrayItem(lua, 3, i);

                if (itemType == luaStringType)
                    comboItem(str(lua, -1), current, choice, changed);

                vm.setTop(lua, -2);

                if (itemType != luaStringType)
                    break;
            }
        }
        else
        {
            size_t len = 0;
            char* list = str(lua, 3, "", &len);

            for (size_t pos = 0; pos < len; pos += strlen(list + pos) + 1)
                if (list[pos])
                    comboItem(list + pos, current, choice, changed);
        }

        ImGui::EndCombo();
    }

    vm.pushString(lua, choice, strlen(choice));
    luaBoolean(lua, changed);
    return 2;
}

static StyleVar styleVars[] = {{"alpha", ImGuiStyleVar_Alpha}, {"disabled_alpha", ImGuiStyleVar_DisabledAlpha},
    {"window_padding", ImGuiStyleVar_WindowPadding}, {"window_rounding", ImGuiStyleVar_WindowRounding},
    {"window_border_size", ImGuiStyleVar_WindowBorderSize}, {"window_min_size", ImGuiStyleVar_WindowMinSize},
    {"window_title_align", ImGuiStyleVar_WindowTitleAlign}, {"child_rounding", ImGuiStyleVar_ChildRounding},
    {"child_border_size", ImGuiStyleVar_ChildBorderSize}, {"popup_rounding", ImGuiStyleVar_PopupRounding},
    {"popup_border_size", ImGuiStyleVar_PopupBorderSize}, {"frame_padding", ImGuiStyleVar_FramePadding},
    {"frame_rounding", ImGuiStyleVar_FrameRounding}, {"frame_border_size", ImGuiStyleVar_FrameBorderSize},
    {"item_spacing", ImGuiStyleVar_ItemSpacing}, {"item_inner_spacing", ImGuiStyleVar_ItemInnerSpacing},
    {"cell_padding", ImGuiStyleVar_CellPadding}, {"indent_spacing", ImGuiStyleVar_IndentSpacing},
    {"scrollbar_size", ImGuiStyleVar_ScrollbarSize}, {"scrollbar_rounding", ImGuiStyleVar_ScrollbarRounding},
    {"grab_min_size", ImGuiStyleVar_GrabMinSize}, {"grab_rounding", ImGuiStyleVar_GrabRounding},
    {"tab_rounding", ImGuiStyleVar_TabRounding}, {"button_text_align", ImGuiStyleVar_ButtonTextAlign},
    {"selectable_text_align", ImGuiStyleVar_SelectableTextAlign},
    {"table_angled_headers_angle", ImGuiStyleVar_TableAngledHeadersAngle}};

static ImGuiStyleVar styleVar(Lua* lua)
{
    char* name = str(lua, 1);

    for (uint32_t i = 0; i < _countof(styleVars); i++)
        if (!strcmp(styleVars[i].name, name))
            return styleVars[i].id;

    fail(lua, "unknown imgui style variable");
    return ImGuiStyleVar_Alpha;
}

static ImGuiCol styleColor(Lua* lua)
{
    char* name = str(lua, 1);

    for (int32_t i = 0; i < ImGuiCol_COUNT; i++)
    {
        LPCSTR styleName = ImGui::GetStyleColorName(i);
        char* inputName = name;

        while (*styleName && *inputName)
        {
            if (*inputName == '_')
            {
                inputName++;
                continue;
            }

            if (tolower((uint8_t)*styleName) != tolower((uint8_t)*inputName))
                break;

            styleName++;
            inputName++;
        }

        if (!*styleName && !*inputName)
            return i;
    }

    fail(lua, "unknown imgui style color");
    return ImGuiCol_Text;
}

static ImGuiMouseButton mouseButton(Lua* lua)
{
    char* text = str(lua, 1);

    if (!strcmp(text, "right"))
        return ImGuiMouseButton_Right;

    if (!strcmp(text, "middle"))
        return ImGuiMouseButton_Middle;

    return ImGuiMouseButton_Left;
}

static int32_t widgetBeginWindow(Lua* lua)
{
    char* title = str(lua, 1);

    if (!*drawnPanelTitle.text)
        drawnPanelTitle = formatLabel("%.*s", (int32_t)(ImGui::FindRenderedTextEnd(title) - title), title);

    if (inlineState)
        return luaBoolean(lua, true);

    return luaBoolean(lua, ImGui::Begin(title, nullptr, integer(lua, 3)));
}

static int32_t widgetEndWindow(Lua*)
{
    if (!inlineState)
        ImGui::End();

    return 0;
}

static int32_t widgetBeginChild(Lua* lua)
{
    return luaBoolean(lua, ImGui::BeginChild(str(lua, 1), xy(lua, 2), integer(lua, 3), integer(lua, 4)));
}

static int32_t widgetEndChild(Lua*)
{
    ImGui::EndChild();
    return 0;
}

static int32_t widgetSetNextWindowSize(Lua* lua)
{
    char* cond = str(lua, 2, "first_use_ever");
    ImGuiCond when = ImGuiCond_FirstUseEver;

    if (!strcmp(cond, "always"))
        when = ImGuiCond_Always;

    ImGui::SetNextWindowSize(xy(lua, 1), when);
    return 0;
}

static int32_t widgetSetNextWindowSizeConstraints(Lua* lua)
{
    ImGui::SetNextWindowSizeConstraints(xy(lua, 1), xy(lua, 2));
    return 0;
}

static int32_t widgetText(Lua* lua)
{
    ImGui::TextUnformatted(str(lua, 1));
    return 0;
}

static int32_t widgetTextUnformatted(Lua* lua)
{
    ImGui::TextUnformatted(str(lua, 1));
    return 0;
}

static int32_t widgetTextDisabled(Lua* lua)
{
    ImGui::TextDisabled("%s", str(lua, 1));
    return 0;
}

static int32_t widgetTextColored(Lua* lua)
{
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(color(lua, 1)), "%s", str(lua, 2));
    return 0;
}

static int32_t widgetTextLinkOpenUrl(Lua* lua)
{
    ImGui::TextLinkOpenURL(str(lua, 1), str(lua, 2));
    return 0;
}

static int32_t widgetBullet(Lua*)
{
    ImGui::Bullet();
    return 0;
}

static int32_t widgetBulletText(Lua* lua)
{
    ImGui::BulletText("%s", str(lua, 1));
    return 0;
}

static int32_t widgetCheckbox(Lua* lua)
{
    bool value = luaFlag(lua, 2);
    bool changed = ImGui::Checkbox(str(lua, 1), &value);
    luaBoolean(lua, value);
    luaBoolean(lua, changed);
    return 2;
}

static int32_t widgetButton(Lua* lua)
{
    ImVec2 size{-FLT_MIN, 0};

    if (!inlineState)
        size = xy(lua, 2);

    return luaBoolean(lua, ImGui::Button(str(lua, 1), size));
}

static int32_t widgetSmallButton(Lua* lua)
{
    return luaBoolean(lua, ImGui::SmallButton(str(lua, 1)));
}

static int32_t widgetInvisibleButton(Lua* lua)
{
    return luaBoolean(lua, ImGui::InvisibleButton(str(lua, 1), xy(lua, 2)));
}

static int32_t widgetCollapsingHeader(Lua* lua)
{
    return luaBoolean(lua, ImGui::CollapsingHeader(str(lua, 1), integer(lua, 2)));
}

static int32_t widgetSelectable(Lua* lua)
{
    return luaBoolean(lua, ImGui::Selectable(str(lua, 1), luaFlag(lua, 2)));
}

static int32_t widgetSliderFloat(Lua* lua)
{
    float value = (float)num(lua, 2);
    bool changed = ImGui::SliderFloat(
        str(lua, 1), &value, (float)num(lua, 3), (float)num(lua, 4), widgetFormat(lua, 5, false, "%.3f"));
    return edited(lua, value, changed);
}

static int32_t widgetSliderInt(Lua* lua)
{
    int32_t value = integer(lua, 2);
    bool changed =
        ImGui::SliderInt(str(lua, 1), &value, integer(lua, 3), integer(lua, 4), widgetFormat(lua, 5, true, "%d"));
    return edited(lua, value, changed);
}

static int32_t widgetVsliderFloat(Lua* lua)
{
    float value = (float)num(lua, 3);
    bool changed = ImGui::VSliderFloat(
        str(lua, 1), xy(lua, 2), &value, (float)num(lua, 4), (float)num(lua, 5), widgetFormat(lua, 6, false, "%.3f"));
    return edited(lua, value, changed);
}

static int32_t widgetInputFloat(Lua* lua)
{
    float value = (float)num(lua, 2);
    bool changed = ImGui::InputFloat(
        str(lua, 1), &value, (float)num(lua, 3), (float)num(lua, 4), widgetFormat(lua, 5, false, "%.3f"));
    return edited(lua, value, changed);
}

static int32_t widgetInputInt(Lua* lua)
{
    int32_t value = integer(lua, 2);
    bool changed = ImGui::InputInt(str(lua, 1), &value, integer(lua, 3, 1), integer(lua, 4, 100));
    return edited(lua, value, changed);
}

static int32_t widgetInputTextWithHint(Lua* lua)
{
    char* initial = str(lua, 3);
    static char* buffer;
    static size_t capacity;
    size_t length = strlen(initial);

    if (length > INT_MAX - 1024)
        fail(lua, "imgui input too long");

    if (length + 1024 > capacity)
    {
        capacity = length + 1024;
        buffer = (char*)realloc(buffer, capacity);
    }

    memcpy(buffer, initial, length + 1);

    bool changed = ImGui::InputTextWithHint(str(lua, 1), str(lua, 2), buffer, capacity);
    vm.pushString(lua, buffer, strlen(buffer));
    luaBoolean(lua, changed);
    return 2;
}

static int32_t widgetBeginTable(Lua* lua)
{
    int32_t cols = integer(lua, 2);

    if (cols < 1 || cols > IMGUI_TABLE_MAX_COLUMNS)
        fail(lua, "invalid imgui table column count");

    return luaBoolean(lua, ImGui::BeginTable(str(lua, 1), cols, integer(lua, 3), xy(lua, 4)));
}

static int32_t widgetEndTable(Lua*)
{
    ImGui::EndTable();
    return 0;
}

static int32_t widgetTableSetupColumn(Lua* lua)
{
    ImGui::TableSetupColumn(str(lua, 1), integer(lua, 2), (float)num(lua, 3));
    return 0;
}

static int32_t widgetTableNextRow(Lua*)
{
    ImGui::TableNextRow();
    return 0;
}

static int32_t widgetTableNextColumn(Lua* lua)
{
    return luaBoolean(lua, ImGui::TableNextColumn());
}

static int32_t widgetTableHeadersRow(Lua*)
{
    ImGui::TableHeadersRow();
    return 0;
}

static int32_t widgetTableAngledHeadersRow(Lua*)
{
    ImGui::TableAngledHeadersRow();
    return 0;
}

static int32_t widgetTableSetBgColor(Lua* lua)
{
    ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, color(lua, 2));
    return 0;
}

static int32_t widgetColumns(Lua* lua)
{
    ImGui::Columns(integer(lua, 1, 1), str(lua, 2, nullptr), luaFlag(lua, 3, true));
    return 0;
}

static int32_t widgetNextColumn(Lua*)
{
    ImGui::NextColumn();
    return 0;
}

static int32_t widgetSetColumnWidth(Lua* lua)
{
    ImGui::SetColumnWidth(integer(lua, 1), (float)num(lua, 2));
    return 0;
}

static int32_t widgetSameLine(Lua* lua)
{
    ImGui::SameLine((float)num(lua, 1), (float)num(lua, 2, -1));
    return 0;
}

static int32_t widgetNewLine(Lua*)
{
    ImGui::NewLine();
    return 0;
}

static int32_t widgetSpacing(Lua*)
{
    ImGui::Spacing();
    return 0;
}

static int32_t widgetDummy(Lua* lua)
{
    ImGui::Dummy(xy(lua, 1));
    return 0;
}

static int32_t widgetSeparator(Lua*)
{
    ImGui::Separator();
    return 0;
}

static int32_t widgetSeparatorText(Lua* lua)
{
    ImGui::SeparatorText(str(lua, 1));
    return 0;
}

static int32_t widgetIndent(Lua* lua)
{
    ImGui::Indent((float)num(lua, 1));
    return 0;
}

static int32_t widgetUnindent(Lua* lua)
{
    ImGui::Unindent((float)num(lua, 1));
    return 0;
}

static int32_t widgetPushItemWidth(Lua* lua)
{
    ImGui::PushItemWidth((float)num(lua, 1));
    return 0;
}

static int32_t widgetPopItemWidth(Lua*)
{
    ImGui::PopItemWidth();
    return 0;
}

static int32_t widgetSetNextItemWidth(Lua* lua)
{
    ImGui::SetNextItemWidth((float)num(lua, 1));
    return 0;
}

static int32_t widgetPushTextWrapPos(Lua* lua)
{
    ImGui::PushTextWrapPos((float)num(lua, 1));
    return 0;
}

static int32_t widgetPopTextWrapPos(Lua*)
{
    ImGui::PopTextWrapPos();
    return 0;
}

static int32_t widgetPushId(Lua* lua)
{
    ImGui::PushID(str(lua, 1));
    return 0;
}

static int32_t widgetPopId(Lua*)
{
    ImGui::PopID();
    return 0;
}

static int32_t widgetBeginDisabled(Lua* lua)
{
    ImGui::BeginDisabled(luaFlag(lua, 1, true));
    return 0;
}

static int32_t widgetEndDisabled(Lua*)
{
    ImGui::EndDisabled();
    return 0;
}

static int32_t widgetBeginTooltip(Lua* lua)
{
    return luaBoolean(lua, ImGui::BeginTooltip());
}

static int32_t widgetEndTooltip(Lua*)
{
    ImGui::EndTooltip();
    return 0;
}

static int32_t widgetSetTooltip(Lua* lua)
{
    ImGui::SetTooltip("%s", str(lua, 1));
    return 0;
}

static int32_t widgetIsItemHovered(Lua* lua)
{
    return luaBoolean(lua, ImGui::IsItemHovered(integer(lua, 1)));
}

static int32_t widgetIsItemActive(Lua* lua)
{
    return luaBoolean(lua, ImGui::IsItemActive());
}

static int32_t widgetIsItemEdited(Lua* lua)
{
    return luaBoolean(lua, ImGui::IsItemEdited());
}

static int32_t widgetIsMouseClicked(Lua* lua)
{
    return luaBoolean(lua, ImGui::IsMouseClicked(mouseButton(lua)));
}

static int32_t widgetIsMouseDown(Lua* lua)
{
    return luaBoolean(lua, ImGui::IsMouseDown(mouseButton(lua)));
}

static int32_t widgetGetWindowPos(Lua* lua)
{
    return vector2(lua, ImGui::GetWindowPos());
}

static int32_t widgetGetWindowSize(Lua* lua)
{
    return vector2(lua, ImGui::GetWindowSize());
}

static int32_t widgetGetContentRegionAvail(Lua* lua)
{
    return vector2(lua, ImGui::GetContentRegionAvail());
}

static int32_t widgetGetCursorPos(Lua* lua)
{
    return vector2(lua, ImGui::GetCursorPos());
}

static int32_t widgetSetCursorPos(Lua* lua)
{
    ImGui::SetCursorPos(xy(lua, 1));
    return 0;
}

static int32_t widgetGetCursorPosY(Lua* lua)
{
    return luaNumber(lua, ImGui::GetCursorPosY());
}

static int32_t widgetSetCursorPosY(Lua* lua)
{
    ImGui::SetCursorPosY((float)num(lua, 1));
    return 0;
}

static int32_t widgetGetScrollX(Lua* lua)
{
    return luaNumber(lua, ImGui::GetScrollX());
}

static int32_t widgetGetScrollY(Lua* lua)
{
    return luaNumber(lua, ImGui::GetScrollY());
}

static int32_t widgetSetScrollHereY(Lua* lua)
{
    ImGui::SetScrollHereY((float)num(lua, 1, 0.5));
    return 0;
}

static int32_t widgetCalcTextSize(Lua* lua)
{
    return vector2(lua, ImGui::CalcTextSize(str(lua, 1)));
}

static int32_t widgetProgressBar(Lua* lua)
{
    ImGui::ProgressBar((float)num(lua, 1));
    return 0;
}

static int32_t widgetDrawListAddLine(Lua* lua)
{
    ImGui::GetWindowDrawList()->AddLine(xy(lua, 1), xy(lua, 2), color(lua, 3), (float)num(lua, 4, 1));
    return 0;
}

static int32_t widgetDrawListAddText(Lua* lua)
{
    ImGui::GetWindowDrawList()->AddText(xy(lua, 1), color(lua, 2), str(lua, 3));
    return 0;
}

static int32_t widgetSetClipboardText(Lua* lua)
{
    ImGui::SetClipboardText(str(lua, 1));
    return 0;
}

static int32_t widgetPushStyleColor(Lua* lua)
{
    ImGui::PushStyleColor(styleColor(lua), color(lua, 2));
    return 0;
}

static int32_t widgetPopStyleColor(Lua* lua)
{
    ImGui::PopStyleColor(integer(lua, 1, 1));
    return 0;
}

static int32_t widgetGetStyleColor(Lua* lua)
{
    ImVec4 colorValue = ImGui::GetStyleColorVec4(styleColor(lua));
    uint32_t rgba = ImGui::ColorConvertFloat4ToU32({colorValue.w, colorValue.z, colorValue.y, colorValue.x});
    return luaNumber(lua, rgba);
}

static int32_t widgetPushStyleVar(Lua* lua)
{
    ImGuiStyleVar id = styleVar(lua);

    if (ImGui::GetStyleVarInfo(id)->Count == 2)
        ImGui::PushStyleVar(id, xy(lua, 2));
    else
        ImGui::PushStyleVar(id, (float)num(lua, 2));

    return 0;
}

static int32_t widgetPopStyleVar(Lua* lua)
{
    ImGui::PopStyleVar(integer(lua, 1, 1));
    return 0;
}

static int32_t widgetGetStyleVarNumber(Lua* lua)
{
    ImGuiStyleVarInfo* info = (ImGuiStyleVarInfo*)ImGui::GetStyleVarInfo(styleVar(lua));

    if (info->Count != 1)
        fail(lua, "expected scalar style variable");

    return luaNumber(lua, *(float*)info->GetVarPtr(&ImGui::GetStyle()));
}

static int32_t widgetGetStyleVarVector(Lua* lua)
{
    ImGuiStyleVarInfo* info = (ImGuiStyleVarInfo*)ImGui::GetStyleVarInfo(styleVar(lua));

    if (info->Count != 2)
        fail(lua, "expected vector style variable");

    return vector2(lua, *(ImVec2*)info->GetVarPtr(&ImGui::GetStyle()));
}

// Every call here requires an active Lua-owned GUI frame; pure module helpers are separate.
static Binding widgets[] = {
    {"begin_window", widgetBeginWindow},
    {"end_window", widgetEndWindow},
    {"begin_child", widgetBeginChild},
    {"end_child", widgetEndChild},
    {"set_next_window_size", widgetSetNextWindowSize},
    {"set_next_window_size_constraints", widgetSetNextWindowSizeConstraints},
    {"text", widgetText},
    {"text_unformatted", widgetTextUnformatted},
    {"text_disabled", widgetTextDisabled},
    {"text_colored", widgetTextColored},
    {"text_link_open_url", widgetTextLinkOpenUrl},
    {"bullet", widgetBullet},
    {"bullet_text", widgetBulletText},
    {"checkbox", widgetCheckbox},
    {"button", widgetButton},
    {"small_button", widgetSmallButton},
    {"invisible_button", widgetInvisibleButton},
    {"collapsing_header", widgetCollapsingHeader},
    {"selectable", widgetSelectable},
    {"combo", combo},
    {"slider_float", widgetSliderFloat},
    {"slider_int", widgetSliderInt},
    {"vslider_float", widgetVsliderFloat},
    {"input_float", widgetInputFloat},
    {"input_int", widgetInputInt},
    {"input_text_with_hint", widgetInputTextWithHint},
    {"begin_table", widgetBeginTable},
    {"end_table", widgetEndTable},
    {"table_setup_column", widgetTableSetupColumn},
    {"table_next_row", widgetTableNextRow},
    {"table_next_column", widgetTableNextColumn},
    {"table_headers_row", widgetTableHeadersRow},
    {"table_angled_headers_row", widgetTableAngledHeadersRow},
    {"table_set_bg_color", widgetTableSetBgColor},
    {"columns", widgetColumns},
    {"next_column", widgetNextColumn},
    {"set_column_width", widgetSetColumnWidth},
    {"same_line", widgetSameLine},
    {"new_line", widgetNewLine},
    {"spacing", widgetSpacing},
    {"dummy", widgetDummy},
    {"separator", widgetSeparator},
    {"separator_text", widgetSeparatorText},
    {"indent", widgetIndent},
    {"unindent", widgetUnindent},
    {"push_item_width", widgetPushItemWidth},
    {"pop_item_width", widgetPopItemWidth},
    {"set_next_item_width", widgetSetNextItemWidth},
    {"push_text_wrap_pos", widgetPushTextWrapPos},
    {"pop_text_wrap_pos", widgetPopTextWrapPos},
    {"push_id", widgetPushId},
    {"pop_id", widgetPopId},
    {"begin_disabled", widgetBeginDisabled},
    {"end_disabled", widgetEndDisabled},
    {"begin_tooltip", widgetBeginTooltip},
    {"end_tooltip", widgetEndTooltip},
    {"set_tooltip", widgetSetTooltip},
    {"is_item_hovered", widgetIsItemHovered},
    {"is_item_active", widgetIsItemActive},
    {"is_item_edited", widgetIsItemEdited},
    {"is_mouse_clicked", widgetIsMouseClicked},
    {"is_mouse_down", widgetIsMouseDown},
    {"get_window_pos", widgetGetWindowPos},
    {"get_window_size", widgetGetWindowSize},
    {"get_content_region_avail", widgetGetContentRegionAvail},
    {"get_cursor_pos", widgetGetCursorPos},
    {"set_cursor_pos", widgetSetCursorPos},
    {"get_cursor_pos_y", widgetGetCursorPosY},
    {"set_cursor_pos_y", widgetSetCursorPosY},
    {"get_scroll_x", widgetGetScrollX},
    {"get_scroll_y", widgetGetScrollY},
    {"set_scroll_here_y", widgetSetScrollHereY},
    {"calc_text_size", widgetCalcTextSize},
    {"progress_bar", widgetProgressBar},
    {"draw_list_add_line", widgetDrawListAddLine},
    {"draw_list_add_text", widgetDrawListAddText},
    {"set_clipboard_text", widgetSetClipboardText},
    {"push_style_color", widgetPushStyleColor},
    {"pop_style_color", widgetPopStyleColor},
    {"get_style_color", widgetGetStyleColor},
    {"push_style_var", widgetPushStyleVar},
    {"pop_style_var", widgetPopStyleVar},
    {"get_style_var_number", widgetGetStyleVarNumber},
    {"get_style_var_vector", widgetGetStyleVarVector},
};

static int32_t dispatch(Lua* lua)
{
    if (!drawingScript)
        fail(lua, "imgui drawing is only valid inside update_gui");

    int32_t binding = integer(lua, luaFirstUpvalue);

    if (binding < 0 || binding >= (int32_t)_countof(widgets))
        fail(lua, "invalid imgui binding");

    return widgets[binding].function(lua);
}

static void constant(Lua* lua, char* name, int32_t value)
{
    luaNumber(lua, value);
    assign(lua, name);
}

static int32_t moduleScale(Lua* state)
{
    float scale = uiScale;

    if (float* value = vm.toVector(state, 1))
    {
        vm.pushVector(state, value[0] * scale, value[1] * scale, value[2] * scale, value[3] * scale);
        return 1;
    }

    return luaNumber(state, num(state, 1) * scale);
}

static int32_t moduleGetFontSize(Lua* state)
{
    if (drawingScript)
        return luaNumber(state, ImGui::GetFontSize());

    return luaNumber(state, 13.0 * uiScale);
}

static int32_t moduleSetNextWindowCategory(Lua* state)
{
    if (drawingScript)
        panelCategory = str(state, 1);

    return 0;
}

static void fillModule(Lua* lua)
{
    for (int32_t i = 0; i < (int32_t)_countof(widgets); i++)
    {
        vm.pushNumber(lua, i);
        vm.pushClosure(lua, dispatch, widgets[i].name, 1, nullptr);
        assign(lua, widgets[i].name);
    }

    // May run at script load, before any graphics context or frame exists.
    closure(lua, moduleScale, "scale");
    assign(lua, "scale");
    closure(lua, moduleGetFontSize, "get_font_size");
    assign(lua, "get_font_size");
    closure(lua, moduleSetNextWindowCategory, "set_next_window_category");
    assign(lua, "set_next_window_category");
    newTable(lua);
    constant(lua, "default_open", ImGuiTreeNodeFlags_DefaultOpen);
    assign(lua, "tree_node_flags");

    newTable(lua);
    constant(lua, "allow_when_blocked_by_active_item", ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    assign(lua, "hovered_flags");

    newTable(lua);
    constant(lua, "no_nav_inputs", ImGuiWindowFlags_NoNavInputs);
    constant(lua, "no_nav_focus", ImGuiWindowFlags_NoNavFocus);
    assign(lua, "window_flags");

    newTable(lua);
    constant(lua, "scroll_x", ImGuiTableFlags_ScrollX);
    assign(lua, "table_flags");

    newTable(lua);
    constant(lua, "width_fixed", ImGuiTableColumnFlags_WidthFixed);
    constant(lua, "angled_header", ImGuiTableColumnFlags_AngledHeader);
    assign(lua, "table_column_flags");

    newTable(lua);

    // Readable fallbacks for the game's unavailable icon font. Also usable in button IDs.
    static char* icons[] = {"LEAK_REMOVE", "LIGHT_MODE", "COLOR_LENS", "COMPARE_ARROWS", "ELEVATOR", "UNFOLD_MORE",
        "LOCK", "PARK", "ANALYTICS", "VIDEO_CAMERA_FRONT", "BACK_HAND", "HEALING", "GRID_VIEW", "GRAIN", "STYLE",
        "ARROW_CIRCLE_UP", "SEND", "MOTORCYCLE", "THEATER_COMEDY", "GROUPS", "RADIO", "CHECK_BOX_OUTLINE_BLANK",
        "CHECK_BOX", "WARNING", "CAMERA", "PHOTO_CAMERA", "FOLDER", "PLAY_CIRCLE_FILL", "STOP_CIRCLE", "AUTO_AWESOME",
        "CLOUD", "ELDERLY", "DOWNLOADING", "FACE", "CONTROL_CAMERA", "PLAY_CIRCLE", "TASK", "ACCESSIBILITY_NEW",
        "REMOVE", "PLAY_ARROW"};

    for (uint32_t i = 0; i < _countof(icons); i++)
    {
        char* icon = icons[i];
        char key[64];
        snprintf(key, sizeof(key), "ICON_%s", icon);
        vm.pushString(lua, icon, strlen(icon));
        assign(lua, key);
    }

    assign(lua, "icons");
    constant(lua, "_resonant_overlay", 1);
}

static int32_t openModule(Lua* lua)
{
    newTable(lua);
    fillModule(lua);
    return 1;
}

static int32_t modulePopulateCachedImgui(Lua* state)
{
    fillModule(state);
    return 0;
}

// Repair the original empty table in-place if a script required it before installation.
static int32_t repairModule(Lua* lua)
{
    if (vm.getField(lua, luaRegistry, "_MODULES") != luaTableType || vm.getField(lua, -1, "imgui") != luaTableType)
        return 0;

    if (vm.getField(lua, -1, "_resonant_overlay") != 0)
        return 0;

    vm.setTop(lua, -2);

    int32_t table = vm.getTop(lua);
    bool frozen = vm.isReadonly(lua, table) != 0;

    closure(lua, modulePopulateCachedImgui, "populate cached imgui");
    vm.pushValue(lua, table);

    if (frozen)
        vm.setReadonly(lua, table, 0);

    int32_t error = luaPcall(lua, 1, 0);

    if (frozen)
        vm.setReadonly(lua, table, 1);

    if (error)
        fail(lua, str(lua, -1));

    return 0;
}

// The window thread queues commands; Lua and the renderer consume them on
// their respective threads. Noclip reserves its movement keys during flight.
static volatile HWND parent;
static MenuInput menuInput;
static volatile HCURSOR requestedCursor;
static SafetyHookInline cursorWarp;
static HHOOK messageHook;

// Relative mode can recenter before the first queued message after Alt+Tab.
// Only a submitted menu frame can take ownership; closing revokes it at once.
static BOOL WINAPI setCursorPosition(int32_t screenX, int32_t screenY)
{
    HWND owner = parent;

    if (owner && mod.toolsVisible && GetForegroundWindow() == owner)
    {
#ifdef TD_INPUT_LOG
        InterlockedIncrement(&traceDeferred);
#endif
        if (menuInput.cursor.window() == owner)
            menuInput.cursor.deferWarp({screenX, screenY});

        return TRUE;
    }
#ifdef TD_INPUT_LOG
    InterlockedIncrement(&traceWarps);
#endif

    SetCursorPosition original = (SetCursorPosition)cursorWarp.trampoline().address();
    return original(screenX, screenY);
}

static HCURSOR menuIcon()
{
    static HCURSOR arrow = LoadCursorW(nullptr, IDC_ARROW);
    HCURSOR requested = requestedCursor;

    if (requested)
        return requested;

    return arrow;
}

// Only cursor *shape* depends on widgets. Movement is handled by Windows.
static void updateCursorShape(HWND window)
{
    static ImGuiMouseCursor previous = ImGuiMouseCursor_COUNT;
    ImGuiMouseCursor cursor = ImGui::GetMouseCursor();

    if (cursor == previous)
        return;

    previous = cursor;

    LPCWSTR name = IDC_ARROW;

    switch (cursor)
    {
    case ImGuiMouseCursor_TextInput:
        name = IDC_IBEAM;
        break;
    case ImGuiMouseCursor_ResizeAll:
        name = IDC_SIZEALL;
        break;
    case ImGuiMouseCursor_ResizeNS:
        name = IDC_SIZENS;
        break;
    case ImGuiMouseCursor_ResizeEW:
        name = IDC_SIZEWE;
        break;
    case ImGuiMouseCursor_ResizeNESW:
        name = IDC_SIZENESW;
        break;
    case ImGuiMouseCursor_ResizeNWSE:
        name = IDC_SIZENWSE;
        break;
    case ImGuiMouseCursor_Hand:
        name = IDC_HAND;
        break;
    case ImGuiMouseCursor_NotAllowed:
        name = IDC_NO;
        break;
    }

    requestedCursor = LoadCursorW(nullptr, name);

    if (mod.toolsVisible)
        PostMessageW(window, WM_NULL, 0, 0);
}

static bool shortcut(MSG& message, bool down, bool up)
{
    static int32_t wheel{};
    static bool captured[256]{};
    static bool middle{};
    Options& options = mod.options;

    if (message.message == WM_KILLFOCUS)
    {
        memset(captured, 0, sizeof(captured));
        wheel = 0;
        middle = false;
        mod.player.count = 0;
        mod.warp = {};
        return false;
    }

    if (message.message == WM_MBUTTONUP && middle)
    {
        middle = false;
        return true;
    }

    if (options.enabled && (message.message == WM_MOUSEWHEEL || message.message == WM_MBUTTONDOWN) &&
        (GET_KEYSTATE_WPARAM(message.wParam) & MK_CONTROL))
    {
        options.page = 0;

        if (message.message == WM_MBUTTONDOWN)
        {
            middle = true;
            wheel = 0;
            mod.browse.add({BrowseCommand::automatic});
            return true;
        }

        wheel -= GET_WHEEL_DELTA_WPARAM(message.wParam);
        int32_t steps = wheel / WHEEL_DELTA;

        if (steps)
        {
            mod.browse.add({BrowseCommand::scroll, steps});
            wheel %= WHEEL_DELTA;
        }

        return true;
    }

    if ((!down && !up) || message.wParam >= _countof(captured))
        return false;

    WPARAM key = message.wParam;

    if (up)
    {
        if (key == VK_CONTROL)
            wheel = 0;

        bool consumed = captured[key];
        captured[key] = false;
        return consumed;
    }

    if (message.lParam & (1u << 30))
        return captured[key]; // one command per physical press

    captured[key] = false;

    bool ctrl = GetKeyState(VK_CONTROL) < 0;
    bool alt = GetKeyState(VK_MENU) < 0 || (message.lParam & (1u << 29));

    if (mod.noclip && !mod.toolsVisible && !ctrl && !alt &&
        (key == 'W' || key == 'A' || key == 'S' || key == 'D' || key == 'Q' || key == 'E' || key == VK_SHIFT))
    {
        captured[key] = true;
        return true;
    }

    if (ctrl == alt)
        return false;

    if (key >= '1' && key <= '4')
    {
        PlayerCommand::Kind kind = PlayerCommand::load;

        if (ctrl)
            kind = PlayerCommand::save;

        mod.player.add({kind, (uint32_t)(key - '1')});
        captured[key] = true;
        return true;
    }

    if (!ctrl)
        return false;

    switch (key)
    {
    case 'N':
        mod.player.add({PlayerCommand::toggleFlight});
        break;
    case 'S':
        if (!options.enabled)
        {
            Label warning = "Enable triggers with F6 first";
            mod.notify(warning);
            break;
        }

        mod.browse.add({BrowseCommand::bookmark});
        break;
    case 'B':
    case 'L':
    {
        uint32_t target = loadFilter;

        if (key == 'B')
            target = savedFilter;

        if (options.filter == target)
            options.filter = 0;
        else
            options.filter = target;

        options.enabled = true;
        options.page = 0;
        break;
    }
    case 'T':
        options.order = (options.order + 1) % _countof(orders);
        options.page = 0;
        break;
    case 'E':
        options.spawns = !options.spawns;
        break;
    case 'F':
        options.fight = !options.fight;
        break;
    case 'M':
        options.speedometer = !options.speedometer;
        break;
    case 'C':
        if (mod.toolsVisible)
            return false; // allow copying in an ImGui input

        options.collision = !options.collision;
        break;
    case 'G':
        options.collisionRange = (options.collisionRange + 1) % _countof(collisionRanges);
        break;
    default:
        return false;
    }

    captured[key] = true;
    return true;
}

static LRESULT CALLBACK messages(int32_t code, WPARAM removed, LPARAM data)
{
    if (code == HC_ACTION && removed == PM_REMOVE)
    {
        MSG& message = *(MSG*)data;
        HWND owner = parent;

        if (owner && (message.hwnd == owner || IsChild(owner, message.hwnd)))
        {
#ifdef TD_INPUT_LOG
            traceWatch(owner);

            UINT original = message.message;
            traceIncoming(original);

            if (message.wParam == VK_F10 && (original == WM_KEYDOWN || original == WM_SYSKEYDOWN ||
                                                original == WM_KEYUP || original == WM_SYSKEYUP))
            {
                if ((message.lParam & (1u << 30)) && !(message.lParam & (1u << 31)))
                    traceNote("F10-repeat", original);
                else
                    traceNote("F10", original);
            }
#endif
            bool keyDown = message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN;
            bool keyUp = message.message == WM_KEYUP || message.message == WM_SYSKEYUP;

            if (keyDown || keyUp || message.message == WM_MOUSEWHEEL || message.message == WM_MBUTTONDOWN ||
                message.message == WM_MBUTTONUP || message.message == WM_KILLFOCUS)
            {
                ScopedLock lock(mod.mutex);

                if (menuInput.toggleKey(mod, message) || shortcut(message, keyDown, keyUp))
                    message.message = WM_NULL;
            }

            bool visible = mod.toolsVisible;

            if (visible || menuInput.cursor.window())
                menuInput.sync(owner, visible, menuIcon(), message.message == WM_NULL);

            if (menuInput.consume(message, mod.toolsVisible && menuInput.cursor.window() == owner))
                message.message = WM_NULL;
#ifdef TD_INPUT_LOG
            if (message.message == WM_NULL && original != WM_NULL)
                traceBlocked(original);
#endif
        }
    }

    return CallNextHookEx(nullptr, code, removed, data);
}

static void attachWindow(HWND window)
{
    if (window == parent && messageHook)
        return;

    DWORD pid = 0;
    DWORD tid = GetWindowThreadProcessId(window, &pid);

    if (!tid || pid != GetCurrentProcessId())
        return;

    if (messageHook)
        UnhookWindowsHookEx(messageHook);

    parent = window;
    messageHook = SetWindowsHookExW(WH_GETMESSAGE, messages, plugin, tid);

    if (messageHook)
        TD_TRACE(traceNote("queue-hook", tid));
    else
        TD_TRACE(traceNote("queue-error", GetLastError()));
}

static ImGuiKey key(WPARAM wParam)
{
    if (wParam >= 'A' && wParam <= 'Z')
        return (ImGuiKey)(ImGuiKey_A + wParam - 'A');

    if (wParam >= '0' && wParam <= '9')
        return (ImGuiKey)(ImGuiKey_0 + wParam - '0');

    switch (wParam)
    {
    case VK_LEFT:
        return ImGuiKey_LeftArrow;
    case VK_RIGHT:
        return ImGuiKey_RightArrow;
    case VK_UP:
        return ImGuiKey_UpArrow;
    case VK_DOWN:
        return ImGuiKey_DownArrow;
    case VK_HOME:
        return ImGuiKey_Home;
    case VK_END:
        return ImGuiKey_End;
    case VK_PRIOR:
        return ImGuiKey_PageUp;
    case VK_NEXT:
        return ImGuiKey_PageDown;
    case VK_BACK:
        return ImGuiKey_Backspace;
    case VK_DELETE:
        return ImGuiKey_Delete;
    case VK_INSERT:
        return ImGuiKey_Insert;
    case VK_RETURN:
        return ImGuiKey_Enter;
    case VK_SPACE:
        return ImGuiKey_Space;
    case VK_TAB:
        return ImGuiKey_Tab;
    case VK_ESCAPE:
        return ImGuiKey_Escape;
    case VK_CONTROL:
        return ImGuiMod_Ctrl;
    case VK_SHIFT:
        return ImGuiMod_Shift;
    case VK_MENU:
        return ImGuiMod_Alt;
    default:
        return ImGuiKey_None;
    }
}

static void readInput(ImGuiIO& io, HWND window, float sx, float sy, bool opening)
{
    MenuInput::Batch& input = menuInput.take();
    bool focused = mod.toolsVisible && GetForegroundWindow() == window && menuInput.cursor.window() == window;
    static uint32_t ignoreHeld{};

    if (opening || input.reset || !focused)
    {
        ImGui::ClearActiveID();
        io.ClearEventsQueue();
        io.ClearInputKeys();
        io.ClearInputMouse();
        ignoreHeld = MouseButtons::held();
    }

    io.AddFocusEvent(focused);

    if (!focused)
        return;

    for (uint32_t i = 0; i < input.count; i++)
    {
        MenuInput::Event& event = input.events[i];
        UINT msg = event.msg;
        WPARAM wParam = event.wParam;
        LPARAM lParam = event.lParam;

        if (int32_t button = mouseButton(msg, wParam); button >= 0)
        {
            ignoreHeld &= ~(1u << (button * 2));
            io.AddMousePosEvent(sx * GET_X_LPARAM(lParam), sy * GET_Y_LPARAM(lParam));
            io.AddMouseButtonEvent(button, !buttonUp(msg));
            continue;
        }

        switch (msg)
        {
        case WM_MOUSEWHEEL:
            io.AddMouseWheelEvent(0, (float)GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA);
            break;
        case WM_MOUSEHWHEEL:
            io.AddMouseWheelEvent(-(float)GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA, 0);
            break;
        case WM_CHAR:
            io.AddInputCharacterUTF16((ImWchar16)wParam);
            break;
        default:
        {
            ImGuiKey keyCode = key(wParam);

            if (keyCode != ImGuiKey_None)
                io.AddKeyEvent(keyCode, msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN);
        }
        }
    }

    // Clicks above keep their original coordinates. Hover and drag use the
    // latest position, even if the game receives only raw mouse movement.
    POINT position;

    if (GetCursorPos(&position) && ScreenToClient(window, &position))
    {
        io.AddMousePosEvent(sx * position.x, sy * position.y);

        uint32_t held = MouseButtons::held();
        ignoreHeld &= held;

        for (int32_t i = 0; i < 5; i++)
            io.AddMouseButtonEvent(i, (held & ~ignoreHeld & (1u << (2 * i))) != 0);
    }
    else
    {
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    }
}

// The same window, focus and input queue follow the selected tab. Only one
// thread builds a menu frame; Present never waits for a script callback.
static SRWLOCK guiMutex;
static ImGuiContext* gui;
static uint64_t drawingEpoch{};
static Label status;
static uint64_t selected[2] = {UINT64_MAX, UINT64_MAX}; // scripts, world states
static ToolMenu tools;

static void reportLuaError(Lua* lua)
{
    status = str(lua, -1, "script error without message");
    OutputDebugStringA(formatLabel("Resonant ImGui: %s\n", status.text).text);
}

// Titles from the shipped scripts' begin_window calls. Looking up the callback's
// source lets the picker name unopened tools without executing their update_gui.
static PanelDefinition panelDefinitions[] = {
    {"equipment_testing_site_world_state_controller", "world state debugger - Equipment Testing site"},
    {"early_reflections_manager", "Early Reflection Probes Debug"},
    {"color_grading_lut_switcher", "Color Grading LUT Switcher"},
    {"nl_colorchecker_placer", "Color Checker / Macbeth Charts"}, {"nl_exposure_tools", "Exposure Tools"},
    {"nl_visdev_tools", "Composition Guides"}, {"motion_library_helper", "Motion Library Helper"},
    {"elevator", "Elevator Debugger"}, {"audio_ambience_bed_system", "Ambience Bed Debug"},
    {"audio_analysis_system", "Audio Analysis Debugger"}, {"audio_cinematic_system", "Audio Cinematic Manager"},
    {"audio_contact_foley_system", "Audio Contact Foley Debug"}, {"audio_damage_system", "Audio Enemy Damage Debug"},
    {"audio_pattern_env_system", "Audio Patterned Env Debug"}, {"audio_rain_system", "Audio Rain Debug"},
    {"audio_tagging_system", "Audio Tagging System Debug"},
    {"audio_vertical_coverage_system", "Audio Vertical Coverage Debug"}, {"audio_wind_system", "Audio Wind Debug"},
    {"resonant_cycle_system", "Resonant Cycle Debugger"}, {"gap_narrative", "Gap Narrative Debug"},
    {"ranger_barks_system", "Ranger Barks System Debugger"},
    {"systemic_conversations", "Systemic Conversation Debug"}, {"map_screenshot_tool", "Map Screenshot Tool"},
    {"hedron_pattern_controller", "Hedron Pattern Debug"}, {"hedron_vfx_manager", "Hedron GFX Debugger"},
    {"vfx_controller", "Global VFX Controller"}, {"vfx_global_atmospherics_controller", "VFX Particle Spawners"},
    {"wind_lua", "Weather & Time of Day"}, {"ranger_script", "Ranger Behavior Debugger"},
    {"heron_player_idles", "Player Idles"}, {"gap_controller", "Gap Debugger"},
    {"conversation_fixedcamera_setup", " fixedcamera debugger", TitlePart::namePrefix},
    {"conversation_gameplay_fixedcamera", " Gameplay Fixed Camera Conversation Debugger", TitlePart::characterPrefix},
    {"npc_naranim", "Face Idles"}, {"ambiance", "Ambiance System Debugger"},
    {"fixed_camera_helper", "Fixed Camera Helper"}, {"challenge_mode", "Challenge Mode Debug"},
    {"task_board", "Task Board Debugger"}, {"jrpg_core", "JRPG Fullscreen FX"},
    {"oldest_house_lobby_world_state_controller", "world state debugger - Oldest House Lobby"},
    {"fbc_building_lobby_world_state_controller", "world state debugger - FBC building lobby"},
    {"field_hospital_world_state_controller", "world state debugger - Field Hospital"},
    {"field_panopticon_world_state_controller", "world state debugger - Field Panopticon"},
    {"supply_transit_world_state_controller", "world state debugger - Supply Transit"},
    {"sinkhole_cityblock_world_state_controller", "world state streaming debug sinkhole cityblock"},
    {"conversation_gameplay_setup", " Conversation Debugger", TitlePart::characterPrefix},
    {"key_npc_conversations", " GP Conversation Debugger", TitlePart::namePrefix},
    {"leaf_narananim_logic_anim", "Animations: ", TitlePart::entitySuffix},
    {"app_psychic_controller", "Psychic Approach Debugger"},
    {"rescue_mission_flashback_controller", "rescue_mission_flashback_debug"},
    {"dq_s4p1_pattern_attack_save_game_controller", "PATTERN ATTACK JRPG Debugger"}};

static PanelDefinition* findPanel(char* source)
{
    if (*source == '@')
        source++;

    source = shortName(source);

    size_t length = strcspn(source, ".");

    for (uint32_t i = 0; i < _countof(panelDefinitions); i++)
    {
        PanelDefinition& definition = panelDefinitions[i];

        if (!strncmp(source, definition.script, length) && !definition.script[length])
            return &definition;
    }

    return nullptr;
}

static PanelDefinition* callbackPanel(Lua* lua, int32_t callback)
{
    int32_t stack = vm.getTop(lua);
    PanelDefinition* def = nullptr;

    if (vm.getField(lua, luaGlobals, "debug") == luaTableType && vm.getField(lua, -1, "info") == luaFunctionType)
    {
        vm.pushValue(lua, callback);
        vm.pushString(lua, "s", 1);

        if (luaPcall(lua, 2, 1) == 0 && vm.type(lua, -1) == luaStringType)
            def = findPanel(str(lua, -1));
    }

    vm.setTop(lua, stack);
    return def;
}

static Label initialPanelTitle(Lua* lua, int32_t env, uint32_t index)
{
    PanelDefinition* def = callbackPanel(lua, env + 1);

    if (def && def->part == TitlePart::literal)
        return def->title;

    if (def && def->part != TitlePart::entitySuffix)
    {
        if (def->part == TitlePart::namePrefix)
            vm.getField(lua, env, "name");
        else
            vm.getField(lua, env, "character");

        return formatLabel("%s%s", str(lua, -1, "<unknown>"), def->title);
    }

    char* name = "<unknown>";

    if (vm.getField(lua, luaGlobals, "nl_debug_name") == luaFunctionType)
    {
        vm.getField(lua, env, "self");

        if (luaPcall(lua, 1, 1) == 0 && vm.type(lua, -1) == luaStringType)
            name = str(lua, -1);
    }

    if (def)
        return formatLabel("%s%s", def->title, name);

    return formatLabel("%s [%08X]", name, index);
}

static PanelLabel* panelLabels;
static int32_t panelCount;
static int32_t panelCapacity;

static PanelLabel& panelFor(uint64_t entity)
{
    for (int32_t i = 0; i < panelCount; i++)
        if (panelLabels[i].entity == entity)
            return panelLabels[i];

    if (panelCount == panelCapacity)
    {
        panelCapacity = panelCapacity * 2 + 32;
        panelLabels = (PanelLabel*)realloc(panelLabels, panelCapacity * sizeof(PanelLabel));
    }

    PanelLabel& panel = panelLabels[panelCount++];
    panel = {entity};
    return panel;
}

// Query only the named fields of live controllers seen in this trigger
// snapshot. No Lua values or pointers leave this protected callback.
static thread_local LoadList* resolving;

static int32_t resolveLoadFields(Lua* lua)
{
    ScriptContext* context = lua->context;
    int32_t stack = vm.getTop(lua);
    size_t visited = 0;

    for (size_t i = 0; context->control && context->slots && i < context->mask && visited < context->count; i++)
    {
        if (context->control[i] < 0)
            continue;

        visited++;

        ScriptSlot& slot = context->slots[i];
        Entity owner = slot.entity;
        int32_t ref = slot.ref;

        if (ref <= 0)
            continue;

        for (uint32_t j = 0; j < resolving->count; j++)
        {
            LoadBinding& query = resolving->items[j];

            if (query.owner != owner)
                continue;

            if (vm.getArrayItem(lua, luaRegistry, ref) == luaTableType && vm.getField(lua, -1, query.field) > 0)
                query.trigger = vm.toTaggedEntity(lua, -1, luaEntityTag);

            vm.setTop(lua, stack);
        }
    }

    return 0;
}

static PanelLabel* scriptPanel(Lua* lua, WorldData* world, ScriptSlot& slot, int32_t stack)
{
    if (vm.getArrayItem(lua, luaRegistry, slot.ref) != luaTableType ||
        vm.getField(lua, -1, "update_gui") != luaFunctionType)
        return nullptr;

    // The registry can contain an entity before its init callback has run.
    uint32_t index = (uint32_t)slot.entity;

    if (world->locations[index].group == UINT16_MAX)
        return nullptr;

    ScriptComponent* script = findScript(&world, index);

    if (!script || script->state < 3)
        return nullptr;

    PanelLabel& panel = panelFor(slot.entity);

    if (panel.ref == slot.ref && *panel.title.text)
        return &panel;

    static Names names;
    names.reset();

    char* path = scriptPath((Address)script, names);
    PanelDefinition* definition = findPanel(path);
    panel.ref = slot.ref;

    if (definition && definition->part == TitlePart::literal)
        panel.title = definition->title;
    else
        panel.title = initialPanelTitle(lua, stack + 1, index);

    panel.worldState = !strncmp(panel.title.text, "world state ", sizeof("world state ") - 1) ||
                       endsWith(shortName(path), "_world_state_controller");
    return &panel;
}

static void scriptRow(PanelLabel& panel, bool states, uint64_t& choice)
{
    char* title = panel.title.text;

    if (states)
    {
        static char prefix[] = "world state debugger - ";
        static char streaming[] = "world state streaming debug";

        if (!strncmp(title, prefix, sizeof(prefix) - 1))
            title += sizeof(prefix) - 1;

        if (!strncmp(title, streaming, sizeof(streaming) - 1))
            title = "Sinkhole Cityblock";
    }

    char label[sizeof(panel.title.text) + 32];
    snprintf(label, sizeof(label), "%s###script_%016llX", title, panel.entity);

    if (!ImGui::Selectable(label, choice == panel.entity))
        return;

    if (choice == panel.entity)
        choice = UINT64_MAX;
    else
        choice = panel.entity;

    panelCategory = {};
    status = {};
}

// Rediscover live handles each frame; never retain environments or callbacks.
static int32_t scriptList(Lua* lua, bool states)
{
    ScriptContext* context = lua->context;
    WorldData* world = context->world;
    int32_t chosen = 0;
    bool available = false;
    uint64_t& choice = selected[states];

    if (states)
    {
        ImGui::SeparatorText("WORLD STATE CONTROLLERS");
        ImGui::TextWrapped("Choose a loaded area to use its original developer presets. These change world facts.");
        ImGui::Spacing();
    }
    else
    {
        ImGui::SeparatorText("LIVE SCRIPT TOOLS");

        if (choice != UINT64_MAX && *panelCategory.text)
            ImGui::Text("Category: %s", panelCategory.text);
    }

    if (*status.text)
    {
        ImGui::TextWrapped("%s", status.text);

        if (ImGui::Button("Dismiss"))
            status = {};
    }

    int32_t stack = vm.getTop(lua);
    int32_t frameNumber = ImGui::GetFrameCount();
    size_t visited = 0;

    for (size_t i = 0; context->control && context->slots && i < context->mask && visited < context->count; i++)
    {
        if (context->control[i] < 0)
            continue;

        visited++;

        ScriptSlot slot = context->slots[i];
        uint32_t index = (uint32_t)slot.entity;

        if (slot.ref <= 0 || index >= world->slotCount ||
            world->versions[index].generation != (uint32_t)(slot.entity >> 32))
            continue;

        PanelLabel* panel = scriptPanel(lua, world, slot, stack);
        vm.setTop(lua, stack);

        if (!panel)
            continue;

        panel->lastFrame = frameNumber;

        if (states && !panel->worldState)
            continue;

        available = true;
        scriptRow(*panel, states, choice);

        if (choice == slot.entity)
            chosen = slot.ref;
    }

    for (int32_t i = panelCount - 1; i >= 0; i--)
        if (panelLabels[i].lastFrame != frameNumber)
        {
            panelCount--;
            panelLabels[i] = panelLabels[panelCount];
        }

    if (!available && !states)
        ImGui::TextDisabled("No loaded entity scripts define update_gui.");

    if (!available && states)
    {
        ImGui::TextDisabled("No state controller is loaded here.");
        ImGui::TextWrapped(
            "State panels exist for Oldest House Lobby, FBC Building Lobby, Equipment Testing Site, "
            "Field Hospital, Field Panopticon, Supply Transit and Sinkhole Cityblock.");
    }

    if (!chosen)
        choice = UINT64_MAX;

    return chosen;
}

static void runPanel(Lua* lua, int32_t ref, bool states)
{
    int32_t stack = vm.getTop(lua);
    uint64_t& choice = selected[states];

    if (vm.getArrayItem(lua, luaRegistry, ref) != luaTableType || vm.getField(lua, -1, "update_gui") != luaFunctionType)
    {
        vm.setTop(lua, stack);
        return;
    }

    vm.getField(lua, -2, "self");
    drawnPanelTitle = {};
    inlineState = states;

    int32_t error = luaPcall(lua, 1, 0);
    inlineState = false;

    if (*drawnPanelTitle.text)
        panelFor(choice).title = drawnPanelTitle;

    if (error)
    {
        reportLuaError(lua);
        choice = UINT64_MAX;
    }

    vm.setTop(lua, stack);
}

static int32_t panels(Lua* lua)
{
    bool open = true;
    int32_t script = 0;
    bool body = beginTools(tools, open);

    {
        ScopedLock lock(mod.mutex);

        // A frame or Lua callback can span a close and another opening.
        bool current = drawingEpoch == mod.toolsEpoch;

        if (current && !open)
        {
            TD_TRACE(traceNote("X", drawingEpoch));
            mod.closeTools();
        }

        open = current && open;

        if (open && body)
        {
            switch (tools.page)
            {
            case ToolPage::triggers:
                triggerControls(mod.options, mod.triggerSummary, mod.collision.latest);
                break;
            case ToolPage::warp:
                warpControls(tools, mod.snapshots.survey(), mod.stats, mod.nativeJump, mod.warp);
                break;
            case ToolPage::combat:
                combatControls(mod.options, mod.snapshots.survey(), mod.stats);
                break;
            case ToolPage::player:
                playerControls(mod.options, mod.stats, mod.noclip, mod.player, material);
                break;
            case ToolPage::scripts:
                break;
            }
        }
    }

    if (body && open)
    {
        if (lua && tools.page == ToolPage::scripts)
            script = scriptList(lua, false);

        if (lua && tools.page == ToolPage::warp && tools.warpTab == 1)
        {
            if (int32_t ref = scriptList(lua, true))
            {
                ImGui::SeparatorText("PRESETS");
                ImGui::PushID(ref);
                runPanel(lua, ref, true);
                ImGui::PopID();
            }
        }
    }

    endTools();

    if (script)
        runPanel(lua, script, false);

    return 0;
}

static void frame(Lua* lua, HWND window, uint32_t width, uint32_t height)
{
    bool opening;
    PanelFrame* result;

    {
        ScopedLock lock(mod.mutex);

        if (!mod.toolsOpen() || mod.window != window)
            return;

        drawingEpoch = mod.toolsEpoch;
        opening = !mod.panels.latest;
        result = mod.panels.writable();
    }

    RECT rect{};

    if (!GetClientRect(window, &rect) || rect.right <= 0 || rect.bottom <= 0)
        return;

    RestoreContext restore;

    if (!gui)
    {
        gui = ImGui::CreateContext();
        ImGui::SetCurrentContext(gui);

        ImGuiIO& io = ImGui::GetIO();
        setupFonts(io);
        setupToolStyle();
        io.Fonts->Build();
        io.MouseDrawCursor = false;
        io.BackendFlags |= ImGuiBackendFlags_HasMouseCursors;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        io.ConfigErrorRecoveryEnableAssert = false;
        io.ConfigErrorRecoveryEnableTooltip = false;
    }

    ImGui::SetCurrentContext(gui);

    ImGuiIO& io = ImGui::GetIO();
    UINT windowDpi = GetDpiForWindow(window);

    if (!windowDpi)
        windowDpi = 96;

    float dpi = fminf(windowDpi / 96.0f, fmaxf(.75f, fminf(3.f, fminf(width / 460.f, height / 500.f))));

    if (dpi != uiScale)
    {
        ImGui::GetStyle().ScaleAllSizes(dpi / uiScale);
        io.FontGlobalScale = dpi;
        uiScale = dpi;
    }

    io.DisplaySize = {(float)width, (float)height};

    static double last = seconds();
    double now = seconds();
    io.DeltaTime = fmaxf(.001f, fminf(.2f, (float)(now - last)));
    last = now;

    readInput(io, window, io.DisplaySize.x / rect.right, io.DisplaySize.y / rect.bottom, opening);
    ImGui::NewFrame();

    // The ImGui context persists across F10 toggles, including lost focus.
    if (opening)
        ImGui::SetNextWindowFocus();

    ImGuiErrorRecoveryState saved;
    ImGui::ErrorRecoveryStoreState(&saved);

    if (lua)
    {
        int32_t stackTop = vm.getTop(lua);
        closure(lua, panels, "Resonant script tools");
        drawingScript = true;

        if (luaPcall(lua, 0, 0) != 0)
        {
            reportLuaError(lua);
            selected[0] = UINT64_MAX;
        }

        drawingScript = false;
        vm.setTop(lua, stackTop);
    }
    else
    {
        panels(nullptr);
    }

    ImGui::ErrorRecoveryTryToRecoverState(&saved);
    ImGui::Render();
    result->capture(*ImGui::GetDrawData(), tools.page);

    ScopedLock lock(mod.mutex);

    if (mod.toolsEpoch != drawingEpoch)
    {
        TD_TRACE(traceNote("discard-panel", drawingEpoch));
        return;
    }

    updateCursorShape(window);
    mod.panels.latest = result;
}

// Only touch live entity storage during the game update. Finish copying names,
// bounds and Lua links before making this buffer available to Present.
static void sampleWorld(Lua* lua, Address world)
{
    CaptureFlags flags;
    Snapshot* snapshot;

    {
        ScopedLock lock(mod.mutex);
        PanelFrame* panel = mod.panels.latest;
        bool combat = panel && panel->page == ToolPage::combat;
        flags.triggers = mod.options.enabled;
        flags.jumps = panel && panel->page == ToolPage::warp;
        flags.spawns = mod.options.spawns || combat;
        flags.enemies = mod.options.enemies;
        flags.fights = combat && mod.options.fight;

        if (!flags.triggers && !flags.spawns && !flags.jumps && !flags.enemies)
        {
            mod.snapshots.latest = nullptr;
            return;
        }

        flags.range = ranges[mod.options.range];
        flags.showHidden = mod.options.showHidden;
        snapshot = mod.snapshots.writable();
    }

    Camera camera;
    if ((flags.triggers || flags.enemies) && layout.camera(camera))
        flags.camera = &camera;
    else
        flags.triggers = flags.enemies = false;

    capture(*snapshot, layout, flags);

    if (flags.enemies && snapshot->world == world)
    {
        GamePlayer player(lua, false, true);
        player.readEnemies(snapshot->survey, camera.position(), flags.range);
    }

    if (snapshot->world == world && snapshot->loadQueries.count)
    {
        int32_t stack = vm.getTop(lua);
        resolving = &snapshot->loadQueries;
        closure(lua, resolveLoadFields, "resolve load triggers");
        bool ok = luaPcall(lua, 0, 0) == 0;
        resolving = nullptr;
        vm.setTop(lua, stack);

        if (ok)
            snapshot->matchLoads(snapshot->loadQueries);
    }

    ScopedLock lock(mod.mutex);

    if (mod.resetPlayer || snapshot->world != world)
        snapshot = nullptr;

    mod.snapshots.latest = snapshot;

    if (snapshot)
        TD_TRACE(InterlockedIncrement(&traceSnapshots));
}

static void onTick(SafetyHookContext& regs)
{
#ifdef TD_INPUT_LOG
    InterlockedIncrement(&traceTicks);
#endif
    // RCX is lua immediately before native code clears the world context.
    Lua* lua = (Lua*)regs.rcx;

    if (!lua)
        return;

    ScriptContext* ctx = lua->context;
    Address world = layout.world();

    if (!ctx || !world || (Address)ctx->world != world)
        return;

    HWND window;
    bool open;
    bool reset;
    uint32_t width;
    uint32_t height;

    {
        ScopedLock lock(mod.mutex);
        window = mod.window;
        open = mod.toolsOpen();
        reset = mod.resetPlayer;
        width = mod.width;
        height = mod.height;
    }

    if (!window)
        return;

    if (reset)
    {
        panelCount = 0;
        panelCategory = {};
        status = {};
        selected[0] = selected[1] = UINT64_MAX;
        ScopedLock lock(guiMutex);
        tools.world = 0;
    }

    attachWindow(window);
    gameplayTick(lua, layout, world, window);
    sampleWorld(lua, world);

    if (!open || !width || !height || !IsWindowVisible(window))
        return;

    if (!TryAcquireSRWLockExclusive(&guiMutex))
        return;

    if (!tools.needsLua())
    {
        ReleaseSRWLockExclusive(&guiMutex);
        return;
    }

    int32_t stackTop = vm.getTop(lua);
    closure(lua, repairModule, "repair imgui module");

    if (luaPcall(lua, 0, 0) != 0)
        reportLuaError(lua);

    vm.setTop(lua, stackTop);
    frame(lua, window, width, height);
    ReleaseSRWLockExclusive(&guiMutex);
}

void PresentResonantTools(HWND window, uint32_t width, uint32_t height)
{
    if (mod.toolsVisible && menuInput.cursor.needsSync(window, menuIcon()))
        PostMessageW(window, WM_NULL, 0, 0);

    if (!TryAcquireSRWLockExclusive(&guiMutex))
        return;

    if (!tools.needsLua())
        frame(nullptr, window, width, height);

    ReleaseSRWLockExclusive(&guiMutex);
}

bool InstallResonantImGui(Layout& build)
{
    static SRWLOCK installMutex;
    ScopedLock installLock(installMutex);

    if (tickHook && moduleHook)
        return true;

    uintptr_t base = (uintptr_t)GetModuleHandleW(L"CONTROLResonant.exe");

    if (!base)
        return false;

    RuntimeSites sites = runtimeSites(base, build.build);

    if (!sites.build)
        return false;

    layout = build;
    material.mode = (LONG*)materialMode(base, build.build);
    vm.bind(base + sites.vmDelta);
    findScript = (FindScriptComponent)(base + sites.script);

    {
        ScopedLock lock(mod.mutex);
        mod.nativeJump = sites.nativeJump;
    }

    // Cached module tables retain function pointers for the lifetime of the process.
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            (LPCWSTR)&InstallResonantImGui, &plugin))
        return false;

    cursorWarp = safetyhook::create_inline(&SetCursorPos, &setCursorPosition, SafetyHookInline::StartDisabled);

    if (!cursorWarp || !cursorWarp.enable())
        OutputDebugStringA("[Resonant] Could not suspend game cursor recentering.\n");

    if (!sites.controller || !installFlightHook(base + sites.controller, layout))
        OutputDebugStringA("[Resonant] Player collision branch unavailable.\n");

    tickHook = safetyhook::create_mid((void*)(base + sites.tick), onTick);

    if (!tickHook)
        return false;

    moduleHook = safetyhook::create_inline((void*)(base + sites.loader), &openModule);

    if (!moduleHook)
        OutputDebugStringA("[Resonant] Using cached module repair.\n");

    return true;
}
