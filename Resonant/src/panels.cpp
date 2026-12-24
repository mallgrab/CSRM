#include "resonant_imgui.h"
#include "renderer.h"

#include <windows.h>

static float scale()
{
    return ImGui::GetIO().FontGlobalScale;
}

static Label binding(char* name, int32_t action)
{
    Label key = mod.shortcuts.hint(action);
    if (!key.text[0])
        return name;

    return formatLabel("%s (%s)", name, key.text);
}

static void toggle(char* name, bool& value, char* key)
{
    ImGui::Checkbox(name, &value);
    if (!key[0])
        return;

    ImGui::SameLine();
    ImGui::SetCursorPosX(
        ImGui::GetCursorPosX() + fmaxf(0.f, ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(key).x));
    ImGui::TextDisabled("%s", key);
}

static int32_t tabs(char* id, char** names, int32_t count, int32_t selected, bool select = false)
{
    if (!ImGui::BeginTabBar(id))
        return selected;

    select = select || ImGui::IsWindowAppearing();

    for (int32_t i = 0; i < count; i++)
    {
        ImGuiTabItemFlags flags = 0;

        if (select && selected == i)
            flags = ImGuiTabItemFlags_SetSelected;

        if (!ImGui::BeginTabItem(names[i], nullptr, flags))
            continue;

        if (!select)
            selected = i;

        ImGui::EndTabItem();
    }

    ImGui::EndTabBar();
    return selected;
}

static void positionText(Vec3 position)
{
    ImGui::TextDisabled("X   %.2f       Y   %.2f       Z   %.2f", position.x, position.y, position.z);
}

// Both contexts need identical glyph UVs. Keep the default ImGui face first
// and the larger HUD face last; only the DX12 context uploads the atlas.
void setupFonts(ImGuiIO& io)
{
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.Fonts->AddFontDefault();

    char windowsDir[MAX_PATH]{};
    UINT length = GetWindowsDirectoryA(windowsDir, MAX_PATH);

    if (length && length < MAX_PATH)
    {
        char path[MAX_PATH];
        int32_t count = snprintf(path, sizeof(path), "%s\\Fonts\\seguisb.ttf", windowsDir);

        if (count > 0 && count < MAX_PATH && GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES &&
            io.Fonts->AddFontFromFileTTF(path, 22))
            return;
    }

    ImFontConfig cfg;
    cfg.SizePixels = 22;
    io.Fonts->AddFontDefault(&cfg);
}

void setupToolStyle()
{
    ImGui::StyleColorsDark();
    ImVec4* colors = ImGui::GetStyle().Colors;

    // CSRM's BaseUI palette with its default 55/55/55 menu accent.
    float value = 55.f / 255.f;
    ImVec4 dark = ImColor(18, 18, 18, 240);
    ImVec4 surface = ImColor(30, 30, 30, 250);
    ImVec4 accent = ImColor(55, 55, 55, 250);
    ImVec4 hover = ImColor::HSV(0, 0, value + .10f, 245.f / 255.f);
    ImVec4 active = ImColor::HSV(0, 0, value - .18f, 245.f / 255.f);
    ImVec4 bright = ImColor::HSV(0, 0, value + .22f, 245.f / 255.f);

    colors[ImGuiCol_WindowBg] = colors[ImGuiCol_TitleBg] = colors[ImGuiCol_TitleBgActive] = surface;
    colors[ImGuiCol_TitleBgCollapsed] = ImColor(30, 30, 30, 200);
    colors[ImGuiCol_Border] = colors[ImGuiCol_Separator] = {};
    colors[ImGuiCol_FrameBg] = colors[ImGuiCol_Tab] = colors[ImGuiCol_TabDimmed] = dark;
    colors[ImGuiCol_CheckMark] = colors[ImGuiCol_TextLink] = bright;
    colors[ImGuiCol_Button] = colors[ImGuiCol_Header] = colors[ImGuiCol_ResizeGrip] = accent;
    colors[ImGuiCol_TabSelected] = colors[ImGuiCol_TabDimmedSelected] = colors[ImGuiCol_TabSelectedOverline] = accent;
    colors[ImGuiCol_FrameBgHovered] = colors[ImGuiCol_SliderGrab] = colors[ImGuiCol_TabHovered] = hover;
    colors[ImGuiCol_ButtonHovered] = colors[ImGuiCol_HeaderHovered] = colors[ImGuiCol_ResizeGripHovered] = hover;
    colors[ImGuiCol_SeparatorHovered] = colors[ImGuiCol_NavCursor] = colors[ImGuiCol_TextSelectedBg] = hover;
    colors[ImGuiCol_FrameBgActive] = colors[ImGuiCol_SliderGrabActive] = colors[ImGuiCol_SeparatorActive] = active;
    colors[ImGuiCol_ButtonActive] = colors[ImGuiCol_HeaderActive] = colors[ImGuiCol_ResizeGripActive] = active;
}

bool beginTools(ToolMenu& menu, bool& open)
{
    ImVec2 screen = ImGui::GetIO().DisplaySize;
    float unit = scale();
    ImVec2 limit{fmaxf(1.f, screen.x - 32 * unit), fmaxf(1.f, screen.y - 32 * unit)};

    ImGui::SetNextWindowSizeConstraints({fminf(limit.x, 350 * unit), fminf(limit.y, 270 * unit)}, limit);
    ImGui::SetNextWindowSize({fminf(limit.x, 376 * unit), fminf(limit.y, 380 * unit)}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos({screen.x - 20 * unit, 20 * unit}, ImGuiCond_FirstUseEver, {1, 0});
    ImGui::Begin("Tools##GameTools", &open,
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    char* pages[] = {"Triggers", "Warp", "Combat", "Player", "Scripts", "Keys"};
    menu.page = (ToolPage)tabs("pages", pages, _countof(pages), (int32_t)menu.page);
    ImGui::PushID((int32_t)menu.page);
    return ImGui::BeginChild("content", {0, 0});
}

void endTools()
{
    ImGui::EndChild();
    ImGui::PopID();
    ImGui::End();
}

static void physicsStatus(CollisionFrame* collision)
{
    if (!collision)
    {
        ImGui::TextDisabled("Waiting for physics");
        return;
    }

    if (collision->status)
    {
        ImGui::TextDisabled("%s", collision->status);
        return;
    }

    char* limit = "";

    if (collision->limited)
        limit = "   /   Limit reached";

    ImGui::Text("%u shapes   /   %u unsupported%s", collision->shapes, collision->skipped, limit);
}

void triggerControls(Options& settings, TriggerSummary summary, CollisionFrame* collision)
{
    char* status = "";

    if (!summary.eventsAvailable)
        status = "     /     No Lua data";

    if (!settings.enabled)
        status = "     /     Off";

    ImGui::Text("%zu in view     /     %zu saved%s", summary.visible, summary.saved, status);
    ImGui::Checkbox(binding("Draw triggers", Shortcuts::triggers).text, &settings.enabled);
    ImGui::Checkbox(binding("Include hidden", Shortcuts::hidden).text, &settings.showHidden);
    ImGui::SetItemTooltip("Show triggers the game has marked hidden in gray.\n"
                          "Any HideReason flag counts. Scripts set 0x02 with nl_hide.\n"
                          "Hidden doesn't mean off-screen or guarantee the trigger is inactive.");

    ImGui::Checkbox("Draw selected trigger only", &settings.selectedOnly);
    ImGui::SetItemTooltip("Use the Keys tab to configure trigger selection and automatic focus.");

    int32_t filter = (int32_t)settings.filter;

    if (ImGui::Combo(binding("Filter", Shortcuts::filter).text, &filter, filters, (int32_t)_countof(filters)))
    {
        settings.filter = filter;
        settings.page = 0;
    }

    int32_t order = (int32_t)settings.order;

    if (ImGui::Combo(binding("Sort", Shortcuts::sort).text, &order, orders, (int32_t)_countof(orders)))
    {
        settings.order = order;
        settings.page = 0;
    }

    int32_t range = (int32_t)settings.range;

    if (ImGui::Combo(binding("Range", Shortcuts::range).text, &range,
            "15 m\0"
            "35 m\0"
            "75 m\0"
            "150 m\0"
            "300 m\0"))
        settings.range = range;

    ImGui::Checkbox(binding("Draw trigger details", Shortcuts::details).text, &settings.details);
    ImGui::SetItemTooltip("Show the selected trigger and its listeners while drawing triggers,\n"
                          "even on another tab or with Tools closed.");

    if (ImGui::Button(binding("Next listener page", Shortcuts::page).text, {-FLT_MIN, 0}))
        settings.page++;

    ImGui::TextDisabled("See Keys for selection and bookmark shortcuts.");

    ImGui::SeparatorText("Collision");
    toggle("Physics geometry", settings.collision, mod.shortcuts.hint(Shortcuts::collision).text);

    int32_t physics = (int32_t)settings.collisionRange;

    if (ImGui::Combo(binding("Radius", Shortcuts::radius).text, &physics,
            "5 m\0"
            "10 m\0"
            "20 m\0"
            "35 m\0"))
        settings.collisionRange = physics;

    if (settings.collision)
        physicsStatus(collision);

    ImGui::TextDisabled("Cyan: static   Orange: dynamic   Gray: query");
}

static void fightStatus(Survey* survey, PlayerStats& player)
{
    if (!player.mode[0])
    {
        ImGui::TextDisabled("Player mode unavailable");
        return;
    }

    if (strcmp(player.mode, "combat"))
    {
        ImGui::Text("OUT OF COMBAT    /    %s", player.mode);
        return;
    }

    uint32_t count = 0;
    uint32_t remaining = 0;

    // Active counters are sorted first.
    while (survey && count < survey->encounterCount && survey->encounters[count].remaining)
    {
        remaining += survey->encounters[count].remaining;
        count++;
    }

    if (!count)
    {
        ImGui::TextUnformatted("IN COMBAT");
        return;
    }

    if (count == 1)
    {
        Encounter& fight = survey->encounters[0];
        ImGui::Text("IN COMBAT    /    Wave %u of %u    /    %u left", fight.wave, fight.waves, remaining);
        return;
    }

    ImGui::Text("IN COMBAT    /    %u encounters    /    %u left", count, remaining);
}

void combatControls(Options& settings, Survey* survey, PlayerStats& player)
{
    toggle("Enemy spawn points", settings.spawns, mod.shortcuts.hint(Shortcuts::spawns).text);
    ImGui::Checkbox("Enemy information", &settings.enemies);
    toggle("Fight status and wave counters", settings.fight, mod.shortcuts.hint(Shortcuts::fight).text);

    int32_t range = (int32_t)settings.range;

    if (ImGui::Combo(binding("Range", Shortcuts::range).text, &range,
            "15 m\0"
            "35 m\0"
            "75 m\0"
            "150 m\0"
            "300 m\0"))
        settings.range = range;

    if (!settings.fight)
        return;

    ImGui::Separator();
    fightStatus(survey, player);

    ImGui::SeparatorText("Loaded encounters");

    if (!survey)
    {
        ImGui::TextDisabled("Waiting for world data");
        return;
    }

    ImGui::TextDisabled("Spawn points: %u   /   Wave counters: %u", survey->spawnCount, survey->encounterCount);

    if (ImGui::BeginTable("encounters", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp))
    {
        ImGui::TableSetupColumn("Encounter", ImGuiTableColumnFlags_WidthStretch, 1.f);
        ImGui::TableSetupColumn("Wave", ImGuiTableColumnFlags_WidthFixed, 72 * scale());
        ImGui::TableSetupColumn("Left", ImGuiTableColumnFlags_WidthFixed, 46 * scale());
        ImGui::TableHeadersRow();

        for (uint32_t i = 0; i < survey->encounterCount; i++)
        {
            Encounter& fight = survey->encounters[i];
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(fight.name);

            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", fight.name);

            ImGui::TableNextColumn();
            ImGui::Text("%u / %u", fight.wave, fight.waves);
            ImGui::TableNextColumn();
            ImGui::Text("%u", fight.remaining);
        }

        ImGui::EndTable();
    }
}

void playerControls(Options& settings, PlayerStats& player, bool noclip, PlayerQueue& commands, MaterialView& material)
{
    bool fullbright = material.fullbright();
    ImGui::BeginDisabled(!material.mode);

    if (ImGui::Checkbox("Fullbright", &fullbright))
        material.setFullbright(fullbright);

    ImGui::SetItemTooltip("Show diffuse material colors without scene lighting.");
    ImGui::EndDisabled();

    ImGui::Separator();
    toggle("Speedometer (m/s)", settings.speedometer, mod.shortcuts.hint(Shortcuts::speedometer).text);
    ImGui::BeginDisabled(!settings.speedometer);
    toggle("2D   Surface speed", settings.speed2D, "Local X / Z");
    toggle("3D   Total speed", settings.speed3D, "X / Y / Z");
    ImGui::EndDisabled();

    if (!settings.speed2D && !settings.speed3D)
    {
        settings.speedometer = false;
        settings.speed2D = settings.speed3D = true;
    }

    ImGui::SeparatorText("Movement");

    bool fly = noclip;
    toggle("Noclip", fly, mod.shortcuts.hint(Shortcuts::noclip).text);

    if (fly != noclip)
        commands.add({PlayerCommand::toggleFlight});

    ImGui::TextDisabled("WASD: fly   E/Q: local up/down   Shift: 4x");
    ImGui::TextDisabled("Hold LMB or RMB: 10x   Both: 100x");

    ImGui::SeparatorText("Position, gravity and camera");

    if (player.hasPosition)
        positionText(player.position);

    for (uint32_t i = 0; i < 4; i++)
    {
        ImGui::PushID((int32_t)i);

        bool saved = player.savedSlots & (1u << i);
        ImGui::AlignTextToFramePadding();

        if (saved)
            ImGui::Text("0%u    Saved", i + 1);
        else
            ImGui::Text("0%u    Empty", i + 1);

        ImGui::SameLine(130 * scale());

        if (ImGui::Button("Save", {84 * scale(), 0}))
            commands.add({PlayerCommand::save, i});

        ImGui::SetItemTooltip("%s", binding("Save position", Shortcuts::save1 + i).text);
        ImGui::SameLine();
        ImGui::BeginDisabled(!saved);

        if (ImGui::Button("Load", {84 * scale(), 0}))
            commands.add({PlayerCommand::load, i});

        ImGui::SetItemTooltip("%s", binding("Load position", Shortcuts::load1 + i).text);
        ImGui::EndDisabled();
        ImGui::PopID();
    }
}

static void setPosition(ToolMenu& menu, Vec3 position, Entity gravity)
{
    menu.xyz[0] = position.x;
    menu.xyz[1] = position.y;
    menu.xyz[2] = position.z;
    menu.gravity = gravity;
    menu.coordinatesSet = true;
}

static char* jumpKind(JumpPoint& point)
{
    if (point.development)
        return "DEV";

    if (point.stateLink)
        return "STATE";

    if (point.testing)
        return "TEST";

    if (point.startup)
        return "START";

    return "JP";
}

void warpControls(ToolMenu& menu, Survey* survey, PlayerStats& player, bool nativeJump, WarpRequest& request)
{
    char* modes[] = {"Jump points", "World states", "Coordinates"};
    menu.warpTab = tabs("warp", modes, _countof(modes), menu.warpTab, menu.openCoordinates);
    menu.openCoordinates = false;

    if (menu.warpTab == 1)
        return; // The game's own state callbacks are drawn here.

    if (!survey || !survey->world)
    {
        ImGui::TextDisabled("Waiting for world data");
        return;
    }

    if (menu.world != survey->world)
    {
        menu.world = survey->world;
        menu.jump = 0;
        menu.coordinatesSet = false;
    }

    if (menu.warpTab == 2)
    {
        ImGui::SeparatorText("World coordinates");

        if (player.hasPosition)
        {
            if (!menu.coordinatesSet)
                setPosition(menu, player.position, player.gravity);

            positionText(player.position);

            if (ImGui::Button("Use player position"))
                setPosition(menu, player.position, player.gravity);
        }

        ImGui::SetNextItemWidth(-FLT_MIN);

        if (ImGui::InputFloat3("##XYZ", menu.xyz, "%.3f"))
            menu.gravity = 0;

        Vec3 point{menu.xyz[0], menu.xyz[1], menu.xyz[2]};
        char* gravity = "current";

        if (menu.gravity)
            gravity = "saved";

        ImGui::TextDisabled("World X / Y / Z   Gravity: %s", gravity);
        ImGui::BeginDisabled(!player.hasPosition || !point.valid() || request.world);

        if (ImGui::Button("Warp to coordinates", {-FLT_MIN, 0}))
            request = WarpRequest{survey->world, 0, point, menu.gravity};

        ImGui::EndDisabled();
        return;
    }

    ImGui::SetNextItemWidth(-FLT_MIN);

    if (ImGui::InputTextWithHint("##find", "Search name, mission or path", menu.query, sizeof(menu.query)))
        menu.jump = 0;

    ImGui::SetNextItemWidth(180 * scale());

    if (ImGui::Combo("##filter", &menu.filter, "All jump points\0Development flag\0Testing / state links\0Startup\0"))
        menu.jump = 0;

    if (menu.capacity < survey->jumpCount)
    {
        menu.capacity = survey->jumpCount;
        menu.matches = (JumpPoint**)realloc(menu.matches, menu.capacity * sizeof(JumpPoint*));
    }

    int32_t matchCount = 0;
    JumpPoint* selected = nullptr;

    for (uint32_t i = 0; i < survey->jumpCount; i++)
    {
        JumpPoint& jp = survey->jumps[i];

        if (!jp.matches(menu.query, menu.filter))
            continue;

        menu.matches[matchCount++] = &jp;

        if (jp.handle == menu.jump)
            selected = &jp;
    }

    ImGui::SameLine();
    ImGui::TextDisabled("%d of %u points", matchCount, survey->jumpCount);

    if (!menu.jump && matchCount)
    {
        selected = menu.matches[0];
        menu.jump = selected->handle;
    }

    float unit = scale();
    float height = fmaxf(66 * unit, ImGui::GetContentRegionAvail().y - 73 * unit);

    if (ImGui::BeginChild("jump list", {0, height}))
    {
        if (!matchCount)
            ImGui::TextDisabled("No matching jump points in this world.");

        ImGuiListClipper clipper;
        clipper.Begin(matchCount, ImGui::GetTextLineHeightWithSpacing());

        while (clipper.Step())
        {
            for (int32_t i = clipper.DisplayStart; i < clipper.DisplayEnd; i++)
            {
                JumpPoint* jp = menu.matches[i];
                ImGui::PushID((int32_t)jp->handle);

                Label label = formatLabel("%-5s  %s", jumpKind(*jp), jp->title().text);

                if (ImGui::Selectable(label.text, selected == jp))
                {
                    selected = jp;
                    menu.jump = jp->handle;
                }

                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s\n%s", jp->name, jp->path);

                ImGui::PopID();
            }
        }
    }

    ImGui::EndChild();
    ImGui::Separator();

    if (!selected)
    {
        if (menu.jump)
            ImGui::TextDisabled("Destination unloaded. Select another point.");

        return;
    }

    if (selected->hasPosition)
        positionText(selected->position);

    bool canJump = nativeJump && *selected->name;

    if (!canJump)
        ImGui::TextDisabled("Native jump unavailable for this point.");

    if (canJump && selected->stateLink)
        ImGui::TextDisabled("Linked to a jump-completed world state handler.");

    ImGui::BeginDisabled(!canJump || !player.hasPosition || request.world);
    float width = -FLT_MIN;

    if (selected->hasPosition)
        width = -145 * unit;

    if (ImGui::Button("Warp to selected", {width, 0}))
        request = WarpRequest{survey->world, selected->handle};

    ImGui::EndDisabled();

    if (selected->hasPosition)
    {
        ImGui::SameLine();

        if (ImGui::Button("Open coordinates", {-FLT_MIN, 0}))
        {
            setPosition(menu, selected->position, 0);
            menu.warpTab = 2;
            menu.openCoordinates = true;
        }
    }
}

PanelFrame::~PanelFrame()
{
    for (int32_t i = 0; i < capacity; i++)
        IM_DELETE(lists[i]);

    free(lists);
}

void PanelFrame::capture(ImDrawData& source, ToolPage current)
{
    page = current;
    size = source.DisplaySize;

    // Reuse draw buffers across frames. No widget or font-atlas pointers
    // from a script callback are needed by the DX12 renderer.
    if (source.CmdListsCount > capacity)
    {
        lists = (ImDrawList**)realloc(lists, source.CmdListsCount * sizeof(ImDrawList*));

        while (capacity < source.CmdListsCount)
            lists[capacity++] = IM_NEW(ImDrawList)(nullptr);
    }

    listCount = source.CmdListsCount;

    for (int32_t i = 0; i < listCount; i++)
    {
        ImDrawList& input = *source.CmdLists[i];
        ImDrawList& output = *lists[i];
        output.CmdBuffer.resize(input.CmdBuffer.Size);
        output.IdxBuffer.resize(input.IdxBuffer.Size);
        output.VtxBuffer.resize(input.VtxBuffer.Size);

        if (input.CmdBuffer.Size)
            memcpy(output.CmdBuffer.Data, input.CmdBuffer.Data, input.CmdBuffer.size_in_bytes());

        if (input.IdxBuffer.Size)
            memcpy(output.IdxBuffer.Data, input.IdxBuffer.Data, input.IdxBuffer.size_in_bytes());

        if (input.VtxBuffer.Size)
            memcpy(output.VtxBuffer.Data, input.VtxBuffer.Data, input.VtxBuffer.size_in_bytes());

        output.Flags = input.Flags;
    }
}

void PanelFrame::appendTo(ImDrawData& destination, ImTextureID font)
{
    for (int32_t i = 0; i < listCount; i++)
    {
        ImDrawList* list = lists[i];

        // The script bindings expose text and primitives, all from one atlas.
        // Resolve its GPU handle at presentation time, including after resize.
        for (int32_t j = 0; j < list->CmdBuffer.Size; j++)
            list->CmdBuffer[j].TextureId = font;

        destination.CmdLists.push_back(list);
        destination.CmdListsCount++;
        destination.TotalVtxCount += list->VtxBuffer.Size;
        destination.TotalIdxCount += list->IdxBuffer.Size;
    }
}
