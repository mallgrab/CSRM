#include <windows.h>
#include "overlay.h"
#include <imgui.h>

float hudScale()
{
    ImVec2 size = ImGui::GetIO().DisplaySize;
    return fminf(2.5f, fmaxf(0.9f, fminf(size.x / 1440.f, size.y / 900.f)));
}

static ImU32 color(uint32_t rgb, uint32_t alpha = 255)
{
    return IM_COL32(rgb >> 16, (rgb >> 8) & 255, rgb & 255, alpha);
}

static uint32_t accent(Trigger& trigger)
{
    if (trigger.hideReasons)
        return hiddenTint;

    if (trigger.hazard != Hazard::none)
        return hudCoral;

    if (trigger.inside)
        return hudAmber;

    if (trigger.loadHint)
        return loadTint;

    if (trigger.linkCount || *trigger.script)
        return hudMint;

    return hudBlue;
}

static void append(Label& label, char* text)
{
    size_t used = strlen(label.text);
    snprintf(label.text + used, sizeof(label.text) - used, "  /  %s", text);
}

bool Hud::overlaps(Rect rect)
{
    for (uint32_t i = 0; i < occupiedCount; i++)
        if (rect.overlaps(occupied[i]))
            return true;

    return false;
}

void Hud::reserve(Rect rect)
{
    occupied[occupiedCount] = rect;
    occupiedCount++;
}

ImVec2 Hud::screen(Clip point)
{
    return {(1 + point.x / point.w) * screenWidth * 0.5f, (1 - point.y / point.w) * screenHeight * 0.5f};
}

void Hud::fill(Rect rect)
{
    draw->AddRectFilled({rect.left, rect.top}, {rect.right, rect.bottom}, color(hudPanel, 235));
}

float Hud::measure(char* text, float size)
{
    return font->CalcTextSizeA(size * scale, FLT_MAX, 0, text).x;
}

void Hud::text(float leftPos, float topPos, float right, char* str, uint32_t rgb, float size)
{
    if (!*str || leftPos >= right)
        return;

    char* end = str + strlen(str);
    LPCSTR fit{};
    font->CalcTextSizeA(size * scale, right - leftPos, 0, str, end, &fit);
    Label trimmed;

    if (fit < end)
    {
        font->CalcTextSizeA(size * scale, right - leftPos - measure("...", size), 0, str, end, &fit);
        trimmed = formatLabel("%.*s...", (int32_t)(fit - str), str);
        str = trimmed.text;
    }

    draw->AddText(font, size * scale, {leftPos, topPos}, color(rgb), str);
}

uint32_t buildWires(Wire* wires, OverlayFrame& frame, Camera& camera, Options& options, uint32_t lines)
{
    ImU32 inks[] = {color(fixedTint, 135), color(movingTint, 185), color(queryTint, 85)};

    for (uint32_t i = 0; i < lines; i++)
    {
        CollisionLine& line = frame.collision->lines[i];
        wires[i] = {camera.project(line.from), {camera.project(line.to)}, inks[(uint32_t)line.surface]};
    }

    // Send one projected box per trigger, back to front with the focus last.
    TriggerView& view = frame.triggers;
    uint32_t boxes = 0;

    for (uint32_t i = view.drawCount(options); i > 0; i--)
    {
        Trigger& trigger = *view.items[i - 1].trigger;

        if (!trigger.hasBox)
            continue;

        uint32_t alpha = 200;

        if (trigger.hideReasons)
            alpha = 115;

        if (i == 1 && (view.manual || options.details))
            alpha = 255;

        Box& box = trigger.box;
        wires[lines + boxes] = {camera.project(box.center),
            {camera.project(box.halfAxes[0], 0), camera.project(box.halfAxes[1], 0), camera.project(box.halfAxes[2], 0)},
            color(accent(trigger), alpha)};
        boxes++;
    }

    return lines + boxes * 12;
}

void Hud::spawns(Survey& survey)
{
    uint32_t labeled = 0;

    for (uint32_t i = 0; i < survey.spawnCount; i++)
    {
        SpawnPoint& spawn = survey.spawns[i];
        float distance = (spawn.position - camera.position()).length();

        if (distance > ranges[options.range])
            continue;

        Clip projected = camera.project(spawn.position);

        if (!projected.visible())
            continue;

        ImVec2 point = screen(projected);
        float unit = scale;
        float leftPos = point.x;
        float topPos = point.y - 19 * unit;

        if (overlaps({leftPos - 8 * unit, topPos - 8 * unit, leftPos + 8 * unit, point.y}))
            continue;

        draw->AddLine({leftPos, topPos}, {leftPos, point.y}, color(hudRed), 2 * unit);
        draw->AddCircleFilled(point, 2 * unit, color(hudWhite));
        draw->AddQuadFilled({leftPos, topPos - 9 * unit}, {leftPos + 9 * unit, topPos}, {leftPos, topPos + 9 * unit},
            {leftPos - 9 * unit, topPos}, color(hudPanel));
        draw->AddQuadFilled({leftPos, topPos - 7 * unit}, {leftPos + 7 * unit, topPos}, {leftPos, topPos + 7 * unit},
            {leftPos - 7 * unit, topPos}, color(hudRed));
        draw->AddTriangleFilled({leftPos - 3 * unit, topPos - 2 * unit}, {leftPos + 3 * unit, topPos - 2 * unit},
            {leftPos, topPos + 3 * unit}, color(hudWhite));

        if (labeled >= maxSpawnLabels)
            continue;

        char label[32];
        snprintf(label, sizeof(label), "SPAWN   %.0f m", distance);
        Rect rect{
            leftPos + 12 * unit, topPos - 11 * unit, leftPos + 24 * unit + measure(label, 14), topPos + 11 * unit};

        if (rect.right > screenWidth - 6 || rect.top < 6 || overlaps(rect))
            continue;

        fill(rect);
        text(rect.left + 6 * unit, rect.top + 3 * unit, rect.right, label, hudWhite);
        reserve(rect);
        labeled++;
    }
}

Rect Hud::floatingText(float leftPos, float topPos, char* value, float size)
{
    draw->AddText(font, size * scale, {leftPos + scale, topPos + scale}, color(0, 225), value);
    draw->AddText(font, size * scale, {leftPos, topPos}, color(hudWhite), value);
    return {leftPos, topPos, leftPos + measure(value, size), topPos + size * scale};
}

void Hud::enemies(Survey& survey)
{
    uint32_t labeled = 0;

    for (uint32_t i = 0; i < survey.enemyCount && labeled < maxEnemyLabels; i++)
    {
        Enemy& enemy = survey.enemies[i];
        float distance = (enemy.position - camera.position()).length();
        Clip projected = camera.project(enemy.position);

        if (distance > ranges[options.range] || !projected.visible())
            continue;

        char* script = enemy.script;

        if (!*script)
            script = "unavailable";

        Label level;
        Label health("HP unavailable");

        if (enemy.level >= 0)
            level = formatLabel("Lv %d   ", enemy.level);

        if (enemy.health >= 0)
            health = formatLabel("HP %.0f%%", enemy.health * 100);

        if (enemy.health >= 0 && enemy.maximum > 0)
            health = formatLabel("HP %.0f / %.0f (%.0f%%)", enemy.health * enemy.maximum, enemy.maximum, enemy.health * 100);

        Label id = formatLabel("Entity %016llX", enemy.handle);

        if (enemy.globalID && enemy.globalID != UINT64_MAX)
            id = formatLabel("GID %016llX", enemy.globalID);

        Label label = formatLabel("%s%.30s   %.1f m\n%s   Group %u\n%s\nLua: %.48s",
            level.text, enemy.name, distance, health.text, enemy.group, id.text, script);
        ImVec2 size = font->CalcTextSizeA(14 * scale, FLT_MAX, 0, label.text);

        ImVec2 point = screen(projected);
        float top = fmaxf(4, fminf(point.y - size.y, screenHeight - size.y - 4));
        float left = point.x + 14 * scale;
        Rect rect{left, top, left + size.x, top + size.y};

        if (rect.right > screenWidth - 4 || overlaps(rect))
        {
            float right = point.x - 14 * scale;
            rect = {right - size.x, top, right, top + size.y};
        }

        if (rect.left < 4 || overlaps(rect))
            continue;

        floatingText(rect.left, top, label.text, 14);
        reserve(rect);
        labeled++;
    }
}

void Hud::speedometer(PlayerStats& player)
{
    if (!player.hasPosition || (!options.speed2D && !options.speed3D))
        return;

    char line[128];
    int32_t used = 0;

    if (options.speed2D)
        used = snprintf(line, sizeof(line), "2D  %.2f m/s", player.speed.horizontal);

    if (options.speed3D)
    {
        char* gap = "";

        if (used)
            gap = "       ";

        snprintf(line + used, sizeof(line) - used, "%s3D  %.2f m/s", gap, player.speed.spatial);
    }

    float size = 18;
    reserve(floatingText((screenWidth - measure(line, size)) / 2, screenHeight - (size + 24) * scale, line, size));
}

static char* linkDestination(Link& link, Label& label)
{
    char* script = shortName(link.script);
    char* owner = shortName(link.ownerName);

    if (*script && *owner && strcmp(owner, script))
    {
        snprintf(label.text, sizeof(label.text), "%s  /  %s", script, owner);
        return label.text;
    }

    if (*script)
        return script;

    if (*owner)
        return owner;

    snprintf(label.text, sizeof(label.text), "Entity %016llX", link.owner);
    return label.text;
}

Rect Hud::detail(TriggerView& view)
{
    Visible& visible = view.items[0];
    Trigger& trigger = *visible.trigger;
    uint32_t perPage = 4;
    uint32_t pages = (trigger.linkCount + perPage - 1) / perPage;
    uint32_t page = 0;

    if (pages)
        page = options.page % pages;

    uint32_t start = perPage * page;
    uint32_t count = trigger.linkCount - start;

    if (count > perPage)
        count = perPage;

    float height = (66 + 17 * (count + !count)) * scale;
    float right = fminf(410 * scale, screenWidth - 12 * scale);
    float bottom = screenHeight - 12 * scale;

    for (uint32_t i = 0; i < occupiedCount; i++)
        if (occupied[i].overlaps({12 * scale, bottom - height, right, bottom}))
            bottom = occupied[i].top - 8 * scale;

    float topPos = bottom - height;
    Rect rect{12 * scale, topPos, right, bottom};
    fill(rect);

    char* focus = "FOCUS";
    char* saved = "";
    char* shape = "Point";

    if (view.manual)
        focus = "SELECTED";

    if (visible.saved)
        saved = "  SAVED";

    if (trigger.hasBox)
        shape = "Bounds";

    Label id;

    if (trigger.globalID)
        id = formatLabel("ID %016llX", trigger.globalID);
    else
        id = formatLabel("Entity %016llX", trigger.handle);

    Label header = formatLabel("%s %zu/%u%s  /  %s  /  %s", focus, view.position, view.count, saved, shape, id.text);
    float left = 20 * scale, edge = right - 7 * scale;
    text(left, topPos + 5 * scale, edge, header.text, hudMuted, 13);
    text(left, topPos + 20 * scale, edge, trigger.title().text, hudWhite, 16);

    char* category = trigger.category();
    Label description = formatLabel("%s  /  %.1f m", category, visible.distance);

    if (trigger.hideReasons)
    {
        char* reason = "Hidden";

        if (trigger.hideReasons & hiddenByScript)
            reason = "Script hidden";

        description = formatLabel("%s 0x%08X  /  %s", reason, trigger.hideReasons, description.text);
    }

    if (strcmp(trigger.nativeType, "Trigger") && strcmp(category, trigger.nativeType))
        append(description, trigger.nativeType);

    if (*trigger.script)
        append(description, shortName(trigger.script));

    if (trigger.inside)
        append(description, "Inside");

    if (pages > 1)
        description = formatLabel("F4  Links %u/%u   /   %s", page + 1, pages, description.text);

    text(left, topPos + 37 * scale, edge, description.text, hudMuted, 13);
    draw->AddLine({left, topPos + 55 * scale}, {edge, topPos + 55 * scale}, color(dividerTint));

    if (!count)
    {
        char* message = "Event table unavailable";

        if (view.eventsAvailable)
            message = "No registered Lua listeners";

        text(left, topPos + 60 * scale, edge, message, hudMuted);
    }

    for (uint32_t i = 0; i < count; i++)
    {
        Link& link = trigger.links[start + i];
        float row = topPos + (60 + i * 17) * scale;
        Label label;
        char* destination = linkDestination(link, label);

        text(left, row, left + 101 * scale, eventLabel(link.event).text, hudMuted);
        text(left + 105 * scale, row, edge, destination, hudWhite);
    }

    return rect;
}

Hud::Hud(Options& settings, Camera& view) : options(settings), camera(view)
{
}

void Hud::render(OverlayFrame& frame)
{
    TriggerView& view = frame.triggers;

    if (options.speedometer)
        speedometer(frame.player);

    if (*frame.notice.text)
        reserve(floatingText(12 * scale, 12 * scale, frame.notice.text, 15));

    if (options.enabled && options.details && view.count && screenHeight >= 300 && screenWidth >= 350)
        reserve(detail(view));

    if (options.enemies && frame.survey)
        enemies(*frame.survey);

    if (options.spawns && frame.survey)
        spawns(*frame.survey);
}

void drawOverlay(OverlayFrame& frame, Camera& camera, Options& options)
{
    Hud(options, camera).render(frame);
}
