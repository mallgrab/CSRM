#include "resonant_imgui.h"
#include <windowsx.h>

static char* names[Shortcuts::count] = {
    "Toggle tools", "Next listener page", "Include hidden", "Draw triggers", "Cycle filter", "Trigger details",
    "Cycle range", "Cycle sort order", "Previous trigger", "Next trigger", "Automatic focus", "Bookmark trigger",
    "Saved triggers only", "Load triggers only", "Physics geometry", "Cycle physics radius", "Enemy spawn points",
    "Fight status", "Speedometer", "Noclip", "Save position 1", "Save position 2", "Save position 3",
    "Save position 4", "Load position 1", "Load position 2", "Load position 3", "Load position 4"};

Shortcuts::Shortcuts()
{
    reset();
}

void Shortcuts::reset()
{
    int32_t defaults[count] = {
        VK_F10, VK_F4, VK_F5, VK_F6, VK_F7, VK_F8, VK_F9, ctrl | 'T', ctrl | wheelUp, ctrl | wheelDown,
        ctrl | VK_MBUTTON, ctrl | 'S', ctrl | 'B', ctrl | 'L', ctrl | 'C', ctrl | 'G', ctrl | 'E', ctrl | 'F',
        ctrl | 'M', ctrl | 'N', ctrl | '1', ctrl | '2', ctrl | '3', ctrl | '4', alt | '1', alt | '2', alt | '3', alt | '4'};
    memcpy(keys, defaults, sizeof(keys));
    editing = count;
    wheel = 0;
    warning = {};
}

static bool validKey(int32_t chord)
{
    int32_t key = chord & ~(Shortcuts::ctrl | Shortcuts::alt | Shortcuts::shift);
    if (key == VK_MBUTTON || key == Shortcuts::wheelUp || key == Shortcuts::wheelDown)
        return true;

    return key >= VK_TAB && key < 255 && key != VK_ESCAPE && key != VK_SHIFT && key != VK_CONTROL &&
           key != VK_MENU && key != VK_LWIN && key != VK_RWIN && !(key >= VK_LSHIFT && key <= VK_RMENU) &&
           !((chord & Shortcuts::alt) && (key == VK_F4 || key == VK_TAB)) && MapVirtualKeyW(key, MAPVK_VK_TO_VSC);
}

void Shortcuts::load(char* path)
{
    strcpy_s(file, path);
    disabled = GetPrivateProfileIntA("Shortcuts", "Disabled", 0, file) != 0;

    for (int32_t i = 0; i < count; i++)
    {
        int32_t chord = GetPrivateProfileIntA("Shortcuts", names[i], keys[i], file);
        if (!chord && i == tools)
            chord = VK_F10;

        if (chord && !validKey(chord))
            chord = keys[i];

        for (int32_t j = 0; j < i; j++)
            if (keys[j] == chord)
                chord = 0;

        keys[i] = chord;
    }
}

void Shortcuts::save()
{
    wheel = 0;
    warning = {};
    editing = count;

    char section[2048]{};
    int32_t used = sprintf_s(section, "Disabled=%d", disabled) + 1;
    for (int32_t i = 0; i < count; i++)
        used += sprintf_s(section + used, sizeof(section) - used, "%s=%d", names[i], keys[i]) + 1;

    if (!file[0] || !WritePrivateProfileSectionA("Shortcuts", section, file))
        warning = "Could not save shortcuts. Changes apply this session.";
}

static Label keyName(int32_t chord)
{
    if (!chord)
        return "Unbound";

    Label label;
    if (chord & Shortcuts::ctrl)
        strcat_s(label.text, "Ctrl+");
    if (chord & Shortcuts::alt)
        strcat_s(label.text, "Alt+");
    if (chord & Shortcuts::shift)
        strcat_s(label.text, "Shift+");

    int32_t key = chord & ~(Shortcuts::ctrl | Shortcuts::alt | Shortcuts::shift);
    switch (key)
    {
    case Shortcuts::wheelUp:
        strcat_s(label.text, "Wheel up");
        break;
    case Shortcuts::wheelDown:
        strcat_s(label.text, "Wheel down");
        break;
    case VK_MBUTTON:
        strcat_s(label.text, "MMB");
        break;
    default:
        UINT scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC_EX);
        if (scan > 255)
            scan = (scan & 255) | (1 << 8);

        wchar_t name[64]{};
        GetKeyNameTextW(scan << 16, name, _countof(name));
        size_t offset = strlen(label.text);
        WideCharToMultiByte(CP_UTF8, 0, name, -1, label.text + offset, (int32_t)(sizeof(label.text) - offset), nullptr, nullptr);
        break;
    }
    return label;
}

Label Shortcuts::hint(int32_t action)
{
    if (disabled || !keys[action])
        return {};

    return keyName(keys[action]);
}

void Shortcuts::controls()
{
    if (ImGui::Checkbox("Disable shortcuts", &disabled))
        save();

    ImGui::SameLine();
    if (ImGui::Button("Reset bindings"))
    {
        reset();
        save();
    }

    ImGui::TextDisabled("Tools stays active: %s", keyName(keys[tools]).text);
    ImGui::TextWrapped("Click a binding, then press a key, middle mouse or scroll. Ctrl, Alt and Shift can be combined.");
    ImGui::TextDisabled("Esc cancels. Backspace clears a binding.");

    if (warning.text[0])
        ImGui::TextWrapped("%s", warning.text);

    if (!ImGui::BeginTable("keys", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY))
        return;

    for (int32_t i = 0; i < count; i++)
    {
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(names[i]);
        ImGui::TableNextColumn();
        ImGui::PushID(i);
        Label label = keyName(keys[i]);
        if (editing == i)
            label = "Press a key...";

        if (ImGui::Button(label.text, {-FLT_MIN, 0}))
        {
            warning = {};
            if (editing == i)
                editing = count;
            else
                editing = i;
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
}

static void execute(ModState& state, int32_t action)
{
    Options& options = state.options;
    if (action >= Shortcuts::load1)
    {
        state.player.add({PlayerCommand::load, (uint32_t)(action - Shortcuts::load1)});
        return;
    }
    if (action >= Shortcuts::save1)
    {
        state.player.add({PlayerCommand::save, (uint32_t)(action - Shortcuts::save1)});
        return;
    }

    switch (action)
    {
    case Shortcuts::tools:
        state.toggleTools();
        break;
    case Shortcuts::page:
        options.page++;
        break;
    case Shortcuts::hidden:
        options.showHidden = !options.showHidden;
        break;
    case Shortcuts::triggers:
        options.enabled = !options.enabled;
        break;
    case Shortcuts::filter:
        options.filter = (options.filter + 1) % _countof(filters);
        options.page = 0;
        break;
    case Shortcuts::details:
        options.details = !options.details;
        break;
    case Shortcuts::range:
        options.range = (options.range + 1) % _countof(ranges);
        break;
    case Shortcuts::sort:
        options.order = (options.order + 1) % _countof(orders);
        options.page = 0;
        break;
    case Shortcuts::previous:
    case Shortcuts::next:
    {
        options.page = 0;
        int32_t step = 1;
        if (action == Shortcuts::previous)
            step = -1;
        state.browse.add({BrowseCommand::scroll, step});
        break;
    }
    case Shortcuts::automatic:
        options.page = 0;
        state.browse.add({BrowseCommand::automatic});
        break;
    case Shortcuts::bookmark:
        if (options.enabled)
            state.browse.add({BrowseCommand::bookmark});
        else
        {
            Label warning = "Enable Draw triggers first";
            state.notify(warning);
        }
        break;
    case Shortcuts::saved:
    case Shortcuts::loads:
    {
        uint32_t target = loadFilter;
        if (action == Shortcuts::saved)
            target = savedFilter;
        if (options.filter == target)
            target = 0;

        options.filter = target;
        options.enabled = true;
        options.page = 0;
        break;
    }
    case Shortcuts::collision:
        options.collision = !options.collision;
        break;
    case Shortcuts::radius:
        options.collisionRange = (options.collisionRange + 1) % _countof(collisionRanges);
        break;
    case Shortcuts::spawns:
        options.spawns = !options.spawns;
        break;
    case Shortcuts::fight:
        options.fight = !options.fight;
        break;
    case Shortcuts::speedometer:
        options.speedometer = !options.speedometer;
        break;
    case Shortcuts::noclip:
        state.player.add({PlayerCommand::toggleFlight});
        break;
    }
}

bool Shortcuts::handle(ModState& state, MSG& message, int32_t modifiers)
{
    UINT msg = message.message;
    if (msg == WM_KILLFOCUS)
    {
        memset(captured, 0, sizeof(captured));
        wheel = 0;
        editing = count;
        state.player.count = 0;
        state.warp = {};
        return false;
    }

    bool scroll = msg == WM_MOUSEWHEEL;
    int32_t key = (int32_t)message.wParam;
    int32_t delta = GET_WHEEL_DELTA_WPARAM(message.wParam);
    if (scroll)
    {
        key = wheelUp;
        if (delta < 0)
            key = wheelDown;
    }
    else if (msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP)
        key = VK_MBUTTON;
    else if (message.wParam >= _countof(captured))
        return false;

    if (msg == WM_KEYUP || msg == WM_SYSKEYUP || msg == WM_MBUTTONUP)
    {
        if (key == VK_CONTROL || key == VK_MENU || key == VK_SHIFT)
            wheel = 0;

        bool consumed = captured[key];
        captured[key] = false;
        return consumed;
    }

    if (!scroll)
    {
        if (key != VK_MBUTTON && (message.lParam & (1u << 30)))
            return captured[key];

        captured[key] = false;
    }

    int32_t chord = key | modifiers;
    if (editing != count)
    {
        if (key == VK_CONTROL || key == VK_MENU || key == VK_SHIFT)
            return false;

        if (!scroll)
            captured[key] = true;

        warning = {};
        if (key == VK_ESCAPE)
        {
            editing = count;
            return true;
        }

        if (key == VK_BACK && editing != tools)
            chord = 0;
        else if (!validKey(chord))
        {
            warning = "Choose another key. Tools cannot be cleared.";
            return true;
        }

        for (int32_t i = 0; i < count; i++)
        {
            if (chord && keys[i] == chord && editing != i)
            {
                warning = formatLabel("Already assigned to %s.", names[i]);
                return true;
            }
        }

        keys[editing] = chord;
        save();
        return true;
    }

    if (state.noclip && !state.toolsVisible && chord != keys[tools] && chord != keys[noclip] && !(modifiers & (ctrl | alt)) &&
        (key == 'W' || key == 'A' || key == 'S' || key == 'D' || key == 'Q' || key == 'E' || key == VK_SHIFT))
    {
        captured[key] = true;
        return true;
    }

    if (chord == 0 || (disabled && chord != keys[tools]))
        return false;

    if (state.toolsVisible && chord != keys[tools] && (typing || chord == (ctrl | 'C') || (scroll && !modifiers)))
        return false;

    for (int32_t i = 0; i < count; i++)
    {
        if (keys[i] != chord)
            continue;

        if (!state.options.enabled && i >= previous && i <= automatic)
            return false;

        if (!scroll)
        {
            captured[key] = true;
            execute(state, i);
            return true;
        }

        if (wheelMods != modifiers || (wheel < 0) != (delta < 0))
            wheel = 0;

        wheelMods = modifiers;
        wheel += delta;
        int32_t steps = abs(wheel / WHEEL_DELTA);
        wheel %= WHEEL_DELTA;
        for (int32_t step = 0; step < steps; step++)
            execute(state, i);
        return true;
    }

    return false;
}
