#include <windows.h>
#include "browse.h"

static bool matches(Trigger& trigger, Options& options, bool saved)
{
    if (trigger.hideReasons && !options.showHidden)
        return false;

    switch (options.filter)
    {
    case 1:
        return trigger.hasMovementEvent();
    case 2:
        return trigger.linkCount || *trigger.script;
    case 3:
        return trigger.hazard != Hazard::none;
    case loadFilter:
        return trigger.loadHint;
    case savedFilter:
        return saved;
    default:
        return true;
    }
}

// The GPU draws all twelve edges. Selection only needs the center or the
// midpoint of the first edge crossing the viewport, in the original order.
static bool edgeAnchor(Box& box, Camera& camera, Clip& point)
{
    Clip points[8];
    bool behind = true;

    for (uint32_t i = 0; i < 8; i++)
    {
        points[i] = camera.project(box.corner(i));
        behind &= points[i].w < 0.03f;
    }

    if (behind)
        return false;

    for (uint32_t i = 0; i < 8; i++)
    {
        for (uint32_t bit = 1; bit <= 4; bit <<= 1)
        {
            if (i & bit)
                continue;

            Clip left = points[i];
            Clip right = points[i | bit];

            if (!clipEdge(left, right))
                continue;

            point = {(left.x / left.w + right.x / right.w) * 0.5f, (left.y / left.w + right.y / right.w) * 0.5f, 1};
            return true;
        }
    }

    return false;
}

static int32_t compareVisible(void* context, LPCVOID first, LPCVOID second)
{
    uint32_t order = *(uint32_t*)context;
    Visible& left = *(Visible*)first;
    Visible& right = *(Visible*)second;

    if (order == 3)
    {
        if (left.trigger->loadHint != right.trigger->loadHint)
            return right.trigger->loadHint - left.trigger->loadHint;

        if (!!*left.trigger->loadField != !!*right.trigger->loadField)
            return !!*right.trigger->loadField - !!*left.trigger->loadField;
    }

    if (order == 2)
    {
        int32_t comparison = strcmp(left.sortName, right.sortName);

        if (comparison)
            return comparison;
    }

    float leftRank = left.score;
    float rightRank = right.score;

    if (order)
    {
        leftRank = left.distance;
        rightRank = right.distance;
    }

    if (leftRank != rightRank)
        return (leftRank > rightRank) - (leftRank < rightRank);

    return (left.trigger->handle > right.trigger->handle) - (left.trigger->handle < right.trigger->handle);
}

Bookmarks::~Bookmarks()
{
    free(items);
}

bool Bookmarks::contains(Entity id)
{
    for (uint32_t i = 0; i < count; i++)
        if (items[i] == id)
            return true;

    return false;
}

bool Bookmarks::toggle(Entity id)
{
    for (uint32_t i = 0; i < count; i++)
    {
        if (items[i] != id)
            continue;

        count--;
        items[i] = items[count];
        return false;
    }

    if (count == capacity)
    {
        capacity = capacity * 2 + 8;
        items = (Entity*)realloc(items, capacity * sizeof(Entity));
    }

    items[count++] = id;
    return true;
}

TriggerBrowser::~TriggerBrowser()
{
    free(items);
}

Bookmarks& TriggerBrowser::bookmarkSet(Trigger& trigger, Entity& id)
{
    if (trigger.globalID)
    {
        id = trigger.globalID;
        return ids;
    }

    id = trigger.handle;
    return handles;
}

TriggerView TriggerBrowser::update(
    Snapshot& snapshot, Camera& camera, Options& options, float width, float height, BrowseQueue& commands)
{
    if (world != snapshot.world)
    {
        world = snapshot.world;
        handles.count = 0; // Only a GlobalID survives a world change.
        focus = 0;
    }

    if (!focus || filter != options.filter || order != options.order)
    {
        manual = false;
        focus = 0;
        filter = options.filter;
        order = options.order;
    }

    Vec3 eye = camera.position();
    bool moved = eye.x != snapshot.eye.x || eye.y != snapshot.eye.y || eye.z != snapshot.eye.z;
    sortNames.reset();
    TriggerView view;
    view.eventsAvailable = snapshot.eventsAvailable;

    for (uint32_t i = 0; i < snapshot.triggerCount; i++)
    {
        Trigger& trigger = snapshot.triggers[i];
        Entity id;
        Bookmarks& bookmarks = bookmarkSet(trigger, id);
        bool saved = bookmarks.contains(id);

        if (!matches(trigger, options, saved))
            continue;

        Visible visible{&trigger};
        visible.distance = trigger.captureDistance;

        if (moved || visible.distance < 0)
            visible.distance = trigger.distance(eye);

        if (visible.distance > ranges[options.range] && !trigger.inside)
            continue;

        Vec3 center = trigger.origin;

        if (trigger.hasBox)
            center = trigger.box.center;

        Clip point = camera.project(center);
        bool anchored = point.visible() || (trigger.hasBox && edgeAnchor(trigger.box, camera, point));

        if (!anchored && !trigger.inside)
            continue;

        visible.saved = saved;

        if (!order)
        {
            float dx = width * 0.5f;
            float dy = height * 0.5f;

            if (anchored)
            {
                dx *= point.x / point.w;
                dy *= point.y / point.w;
            }

            visible.score = sqrtf(dx * dx + dy * dy) + visible.distance * 2;

            if (trigger.inside)
                visible.score = fminf(visible.score * 0.45f, height * 0.2f + visible.distance);
        }

        if (order == 2)
        {
            Label title = trigger.title();
            visible.sortName = sortNames.store(title.text, strlen(title.text));
        }

        if (view.count == capacity)
        {
            capacity = capacity * 2 + 16;
            items = (Visible*)realloc(items, capacity * sizeof(Visible));
        }

        items[view.count++] = visible;
    }

    if (view.count > 1)
        qsort_s(items, view.count, sizeof(Visible), compareVisible, &order);

    // Act on the trigger the user saw, even if a camera movement or a fresh
    // snapshot changed the list order between the key press and this frame.
    uint32_t index = 0;

    if (focus && (manual || commands.count))
    {
        while (index < view.count && items[index].trigger->handle != focus)
            index++;

        if (index == view.count)
        {
            index = 0;
            manual = false;
        }
    }

    for (uint32_t i = 0; i < commands.count; i++)
    {
        BrowseCommand& cmd = commands.items[i];

        if (cmd.kind == BrowseCommand::automatic)
        {
            index = 0;
            manual = false;
            continue;
        }

        if (!view.count)
        {
            view.notice = "No matching trigger in view";
            continue;
        }

        if (cmd.kind == BrowseCommand::scroll)
        {
            int64_t count = view.count;
            index = (uint32_t)((index + cmd.steps % count + count) % count);
            manual = true;
            continue;
        }

        Visible& visible = items[index];
        Trigger& trigger = *visible.trigger;
        Entity id;
        Bookmarks& bookmarks = bookmarkSet(trigger, id);
        visible.saved = bookmarks.toggle(id);

        char* action = "Removed";

        if (visible.saved)
            action = "Saved";

        view.notice = formatLabel("%s: %s", action, trigger.title().text);

        if (filter == savedFilter && !visible.saved)
        {
            view.count--;
            memmove(items + index, items + index + 1, (view.count - index) * sizeof(Visible));

            if (index >= view.count)
                index = 0;
        }
    }

    view.items = items;
    view.savedCount = ids.count + handles.count;

    if (!view.count)
    {
        focus = 0;
        manual = false;
        return view;
    }

    focus = items[index].trigger->handle;
    view.position = index + 1;
    view.manual = manual;

    if (index)
    {
        Visible selected = items[index];
        memmove(items + 1, items, index * sizeof(Visible));
        items[0] = selected;
    }

    return view;
}
