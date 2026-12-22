#include <windows.h>
#include "world_internal.h"

#include <ctype.h>
#include <stdarg.h>
#include <string.h>

Label formatLabel(char* format, ...)
{
    Label label;
    va_list args;
    va_start(args, format);
    vsnprintf(label.text, sizeof(label.text), format, args);
    va_end(args);
    return label;
}

Names::~Names()
{
    while (first)
    {
        NamePage* page = first;
        first = page->next;
        free(page);
    }
}

void Names::reset()
{
    current = first;

    if (current)
        current->used = 0;
}

// Pages never move: all names in a frame stay valid as more rows are added.
char* Names::store(char* text, size_t length)
{
    if (!text || !length || length > 2048)
        return "";

    while (length && !text[length - 1])
        length--;

    if (!length)
        return "";

    if (!current || current->used + length + 1 > sizeof(current->text))
    {
        NamePage** next = &first;

        if (current)
            next = &current->next;

        if (!*next)
        {
            *next = (NamePage*)malloc(sizeof(NamePage));
            (*next)->next = nullptr;
        }

        current = *next;
        current->used = 0;
    }

    char* result = current->text + current->used;
    memcpy(result, text, length);
    result[length] = 0;
    current->used += (uint32_t)length + 1;
    return result;
}

LoadList::~LoadList()
{
    free(items);
}

void LoadList::add(Entity owner, char* field)
{
    if (count == capacity)
    {
        capacity = capacity * 2 + 8;
        items = (LoadBinding*)realloc(items, capacity * sizeof(LoadBinding));
    }

    items[count++] = {owner, field};
}

Snapshot::~Snapshot()
{
    free(triggers);
    free(listeners);
}

Survey::~Survey()
{
    free(jumps);
    free(starts);
    free(encounters);
}

void Survey::reset()
{
    world = 0;
    jumpCount = 0;
    startCount = 0;
    encounterCount = 0;
    names.reset();
}

bool endsWith(char* text, char* suffix)
{
    size_t length = strlen(text);
    size_t tail = strlen(suffix);
    return length >= tail && !memcmp(text + length - tail, suffix, tail);
}

char* shortName(char* path)
{
    char* name = path;

    for (char* cursor = path; *cursor; cursor++)
        if (*cursor == '/' || *cursor == '\\')
            name = cursor + 1;

    return name;
}

char* scriptPath(Address script, Names& names)
{
    ScriptResource* resource = ((ScriptComponent*)script)->resource;

    if (!resource || !resource->path)
        return "";

    GameString text = resource->path->text;

    if (!text.data || text.length > 2048)
        return "";

    while (text.length && !text.data[text.length - 1])
        text.length--;

    static char* suffixes[] = {".binlua", ".luau", ".lua"};

    for (uint32_t i = 0; i < _countof(suffixes); i++)
    {
        size_t length = strlen(suffixes[i]);

        if (text.length >= length && !memcmp(text.data + text.length - length, suffixes[i], length))
        {
            text.length -= length;
            break;
        }
    }

    return names.store(text.data, text.length);
}

Address Group::column(Key key)
{
    if (!descriptor.dataKeys || !descriptor.offsets || descriptor.dataCount > 2048)
        return 0;

    for (uint32_t i = 0; i < descriptor.dataCount; i++)
        if (descriptor.dataKeys[i] == key && descriptor.offsets[i])
            return base + descriptor.offsets[i];

    return 0;
}

// Walk each component list once rather than searching it again for every tag.
void TriggerTags::scan(Key* keys, uint32_t count, uint32_t* offsets)
{
    if (!keys || count > 2048)
        return;

    for (uint32_t i = 0; i < count; i++)
    {
        if (offsets && !offsets[i])
            continue;

        switch (keys[i])
        {
        case activeAvatarKey:
            avatar = true;
            break;
        case triggerKey:
        case objectKey:
        case engineTriggerKey:
            volume = true;
            break;
        case outOfBoundsKey:
            oob = true;
            break;
        case transitionKey:
            transition = true;
            break;
        case lookAtTriggerKey:
            lookAt = true;
            break;
        case losTriggerKey:
            lineOfSight = true;
            break;
        case visibilityTriggerKey:
            visibility = true;
            break;
        case collisionTriggerKey:
            collision = true;
            break;
        }
    }
}

Handlers::~Handlers()
{
    free(records);
    free(heads);
    free(enterHeads);
}

int32_t Handlers::first(Entity source)
{
    if (!count)
        return -1;

    return heads[(uint32_t)source % count];
}

static EventType* eventType(Key id)
{
    for (uint32_t i = 0; i < _countof(eventTypes); i++)
        if (eventTypes[i].id == id)
            return &eventTypes[i];

    return nullptr;
}

static bool containsText(char* text, char* word)
{
    size_t length = strlen(word);

    for (char* cursor = text; *cursor; cursor++)
        if (!_strnicmp(cursor, word, length))
            return true;

    return false;
}

static bool hazardName(char* value)
{
    size_t size = strlen(value);

    if (!size)
        return false;

    char text[2049];

    if (size >= sizeof(text))
        return false;

    for (size_t i = 0; i < size; i++)
        text[i] = (char)tolower((uint8_t)value[i]);

    text[size] = 0;

    static char* words[] = {"death", "damage", "damaging", "lethal", "hazard", "out_of_bounds", "outofbounds",
        "killzone", "kill_zone", "killvolume", "kill_volume", "kill_trigger", "trigger_kill", "fall_kill",
        "kill_player", "entity_killer", "oob_"};

    for (uint32_t i = 0; i < _countof(words); i++)
    {
        if (strstr(text, words[i]))
            return true;
    }

    return false;
}

// Shipped scripts use names such as trigger_load_arena_2 and
// trigger_load_zone_hiss_once. A transition or name is a hint, not proof.
static bool loadName(char* value)
{
    char* name = shortName(value);
    size_t size = strlen(name);

    if (!size || size > 2048)
        return false;

    char text[2051];
    text[0] = '_';

    for (size_t i = 0; i < size; i++)
    {
        char ch = (char)tolower((uint8_t)name[i]);

        if (ch == '-' || ch == ' ')
            ch = '_';

        text[i + 1] = ch;
    }

    text[size + 1] = '_';
    text[size + 2] = 0;

    static char* words[] = {"_load_", "_unload_", "_loading_", "_preload_", "_stream_", "_streaming_", "_streamed_",
        "_streamin_", "_streamout_", "_transition_", "triggerload", "loadtrigger", "loadzone", "zoneload",
        "streamingtrigger", "triggerstream"};

    for (uint32_t i = 0; i < _countof(words); i++)
        if (strstr(text, words[i]))
            return true;

    return false;
}

// Only cache the two text searches. Slots can be recycled, and names and
// scripts can change in place, so compare both strings before reusing a result.
static NameHints classify(Entity handle, char* name, char* script)
{
    static CachedHints cache[8192];
    CachedHints& entry = cache[handle % _countof(cache)];

    if (!strcmp(entry.name, name) && !strcmp(entry.script, script))
        return entry.hints;

    NameHints hints{loadName(name) || loadName(script), hazardName(name) || hazardName(script)};
    size_t nameSize = strlen(name) + 1;
    size_t scriptSize = strlen(script) + 1;

    if (nameSize <= sizeof(entry.name) && scriptSize <= sizeof(entry.script))
    {
        memcpy(entry.name, name, nameSize);
        memcpy(entry.script, script, scriptSize);
        entry.hints = hints;
    }

    return hints;
}

static void loadQueries(LoadList& out, Entity owner, char* script)
{
    if (!*script)
        return;

    for (uint32_t i = 0; i < out.count; i++)
        if (out.items[i].owner == owner)
            return;

    static LoadController controllers[] = {
        {"hedron_boss_arena_level_script", {"trigger_load_arena_2", "trigger_load_arena_3", "trigger_load_interior_1",
                                               "trigger_load_interior_2", "trigger_load_interior_3"}},
        {"sinkhole_airlock_impossible_corridor_controller", {"trigger_load_zone_hiss_once"}},
        {"app_reach_controller", {"trigger_add_extra_streaming_pos"}},
        {"conduit_surge_controller", {"trigger_add_extra_streaming_pos"}},
        {"con_broken_broken_conduit_controller", {"trigger_streamed_out_shadow_theater_2"}},
        {"dq_s3p1b_the_subway_controller", {"trigger_stream_out_npcs"}}};

    for (uint32_t i = 0; i < _countof(controllers); i++)
    {
        LoadController& controller = controllers[i];

        if (strcmp(script, controller.script))
            continue;

        for (uint32_t j = 0; j < _countof(controller.fields) && controller.fields[j]; j++)
            out.add(owner, controller.fields[j]);

        return;
    }
}

// A kill call in a handler is not proof that the player is its target.
// Only recognize the specific event/script pairs seen in the game scripts.
static Hazard linkedHazard(Key event, char* name, bool hint)
{
    if (event == enterEvent)
    {
        if (!_stricmp(name, "entity_killer"))
            return Hazard::entityKill;

        if (!_stricmp(name, "enemy_death_trigger"))
            return Hazard::enemyKill;

        if (!_stricmp(name, "damaging_surface"))
            return Hazard::toxicSurface;
    }

    if (!_stricmp(name, "out_of_bounds_area") && (event == enterEvent || event == exitEvent))
        return Hazard::oobScript;

    if (hint)
        return Hazard::nameHint;

    return Hazard::none;
}

static bool collectHandlers(WorldData* world, Handlers& result, bool encounters)
{
    uint32_t count = world->environmentCount;
    Key* keys = world->environmentKeys;
    Address* values = world->environmentValues;

    if (!keys || !values || count > 8192)
        return false;

    uint32_t index = 0;

    while (index < count && keys[index] != luaEventsKey)
        index++;

    if (index == count || !values[index])
        return false;

    EventTable* table = *(EventTable**)values[index];

    if (!table)
        return false;

    ArrayHeader active = table->active;
    ArrayHeader holes = table->holes;

    if (active.count > active.capacity || active.count > 262144 || holes.count > active.count ||
        (active.count && !active.data) || (holes.count && !holes.data))
        return false;

    if (!active.count)
        return true;

    if (active.count > result.capacity)
    {
        result.capacity = active.capacity;

        if (result.capacity > 262144)
            result.capacity = active.count;

        result.records = (Handler*)realloc(result.records, result.capacity * sizeof(Handler));
        result.heads = (int32_t*)realloc(result.heads, result.capacity * sizeof(int32_t));
        result.enterHeads = (int32_t*)realloc(result.enterHeads, result.capacity * sizeof(int32_t));
    }

    result.count = active.count;
    memcpy(result.records, (void*)active.data, result.count * sizeof(Handler));
    memset(result.heads, -1, result.count * sizeof(int32_t));

    if (encounters)
        memset(result.enterHeads, -1, result.count * sizeof(int32_t));

    uint32_t* removed = (uint32_t*)holes.data;

    for (uint32_t i = 0; i < holes.count; i++)
        if (removed[i] < result.count)
            result.records[removed[i]].ref = 0;

    // Reuse the copied nextSource links. Reverse insertion preserves engine order.
    for (int32_t i = (int32_t)result.count - 1; i >= 0; i--)
    {
        Handler& handler = result.records[i];

        if (handler.ref <= 0 || handler.event == UINT32_MAX || !handler.source || handler.owner == UINT64_MAX)
        {
            handler.ref = 0;
            continue;
        }

        int32_t& head = result.heads[(uint32_t)handler.source % result.count];
        handler.nextSource = head;
        head = i;

        if (encounters && handler.event == enterEvent)
        {
            int32_t& enter = result.enterHeads[(uint32_t)handler.owner % result.count];
            handler.nextOwner = enter;
            enter = i;
        }
    }

    return true;
}

static Identity identity(Group& group, uint32_t row, Names& pool)
{
    Identity id;
    GameString* names = (GameString*)group.column(nameKey);

    if (names)
        id.name = pool.store(names[row].data, names[row].length);

    ScriptComponent* scripts = (ScriptComponent*)group.column(scriptKey);

    if (scripts)
        id.script = scriptPath((Address)&scripts[row], pool);

    return id;
}

static bool ownerIdentity(
    EntityLocation* locations, uint64_t slots, Group* groups, uint32_t count, Entity owner, Names& pool, Identity& id)
{
    uint32_t slot = (uint32_t)owner;

    if (slot >= slots || !locations)
        return false;

    EntityLocation location = locations[slot];
    uint16_t index = location.group;
    uint32_t row = location.row;

    if (index >= count)
        return false;

    Group& group = groups[index];

    if (row >= group.rows || ((Entity*)(group.base + groupEntitiesOffset))[row] != owner)
        return false;

    id = identity(group, row, pool);
    return true;
}

static bool containsAvatar(TriggerObjects& objects, Entity avatar)
{
    ArrayHeader list = objects.current;

    if (!avatar || !list.data || list.count > list.capacity || list.count > 4096)
        return false;

    Entity* handles = (Entity*)list.data;

    for (uint32_t i = 0; i < list.count; i++)
        if (handles[i] == avatar)
            return true;

    return false;
}

// The jump-point string is inline for short names and indirect for longer ones.
static char* jumpName(JumpComponent& row, Names& names)
{
    uint32_t header = row.storage;
    uint32_t size = row.length;
    uint32_t units = header & jumpUnitsMask;
    uint32_t tag = header >> 24;
    uint32_t localBits = tag * 8;

    if (tag >= 128)
        localBits = tag * 256 - jumpExtendedBias;

    char* address = row.name;

    if (units * 8 > localBits)
        memcpy(&address, row.name, sizeof(address));

    if (units * 8 <= localBits && size > sizeof(row.name))
        return "";

    return names.store(address, size);
}

static bool waveCounters(EncounterComponent& data, Encounter& fight)
{
    fight.waves = data.waves;

    uint32_t current = data.current;

    if (fight.waves > 4096 || current >= fight.waves)
        return false;

    fight.wave = current + 1;

    for (uint32_t j = 0; j < _countof(data.enemies); j++)
    {
        ArrayHeader array = data.enemies[j];

        if (array.count > array.capacity || array.count > 4096 || (array.count && !array.data))
            return false;

        WaveEntry* entries = (WaveEntry*)array.data;

        for (uint32_t i = 0; i < array.count; i++)
        {
            if (entries[i].remaining > 65536 - fight.remaining)
                return false;

            fight.remaining += entries[i].remaining;
        }
    }

    return true;
}

static void surveyGroup(Group& group, CaptureFlags flags, Survey& out)
{
    JumpComponent* jumps = nullptr;
    EncounterComponent* fights = nullptr;

    if (flags.jumps)
        jumps = (JumpComponent*)group.column(jumpKey);

    if (flags.encounters || flags.fights)
        fights = (EncounterComponent*)group.column(encounterKey);

    if (!jumps && !fights)
        return;

    Entity* entities = (Entity*)(group.base + groupEntitiesOffset);
    Pose* poses = (Pose*)group.column(transformKey);
    GameString* names = (GameString*)group.column(nameKey);

    if (jumps && out.jumpCount + group.rows > out.jumpCapacity)
    {
        out.jumpCapacity = out.jumpCount * 2 + group.rows;
        out.jumps = (JumpPoint*)realloc(out.jumps, out.jumpCapacity * sizeof(JumpPoint));
    }

    if (fights && out.encounterCount + group.rows > out.encounterCapacity)
    {
        out.encounterCapacity = out.encounterCount * 2 + group.rows;
        out.encounters = (Encounter*)realloc(out.encounters, out.encounterCapacity * sizeof(Encounter));
    }

    for (uint32_t i = 0; i < group.rows; i++)
    {
        Entity entity = entities[i];

        if (!entity || entity == UINT64_MAX)
            continue;

        bool positioned = poses && poses[i].valid();
        char* path = "";

        if (names)
            path = out.names.store(names[i].data, names[i].length);

        if (jumps)
        {
            JumpComponent& row = jumps[i];
            JumpPoint& point = out.jumps[out.jumpCount++];
            point = {};
            point.handle = entity;
            point.name = jumpName(row, out.names);
            point.path = path;
            point.development = row.development == 1;
            point.startup = row.startup == 1;
            point.hasPosition = positioned;

            if (positioned)
                point.position = poses[i].position;

            static char* markers[] = {"testing_setup", "jp_debug", "wsg_jp", "debug_jp"};

            for (uint32_t j = 0; j < _countof(markers); j++)
                if (containsText(path, markers[j]) || containsText(point.name, markers[j]))
                {
                    point.testing = true;
                    break;
                }
        }

        if (fights)
        {
            Encounter fight;

            // Idle encounters can have no current wave until combat starts.
            if (flags.fights && !waveCounters(fights[i], fight))
                fight = {};

            fight.handle = entity;
            fight.path = path;
            fight.name = shortName(path);
            fight.hasPosition = positioned;

            if (positioned)
                fight.position = poses[i].position;

            if (!*fight.name)
            {
                char text[32];
                int32_t length = snprintf(text, sizeof(text), "Encounter %08X", (uint32_t)entity);
                fight.name = out.names.store(text, length);
            }

            out.encounters[out.encounterCount++] = fight;
        }
    }
}

static void addStart(Survey& survey, Encounter& fight, Entity trigger)
{
    for (uint32_t i = fight.firstStart; i < survey.startCount; i++)
        if (survey.starts[i].trigger == trigger)
            return;

    Pose* pose = (Pose*)component(survey.world, trigger, transformKey, sizeof(Pose));

    if (!pose || !pose->valid())
        return;

    EncounterStart start;
    start.trigger = trigger;
    start.position = pose->position;
    CollisionTemplate* collision = (CollisionTemplate*)component(survey.world, trigger, shapeKey, sizeof(CollisionTemplate));

    if (collision && collision->shape && collision->shape->bounds.valid())
        start.position = Box::from(*pose, collision->shape->bounds).center;

    GameString* name = (GameString*)component(survey.world, trigger, nameKey, sizeof(GameString));

    if (name)
        start.path = survey.names.store(name->data, name->length);

    uint32_t* hidden = (uint32_t*)component(survey.world, trigger, hideKey, sizeof(uint32_t));
    start.hidden = hidden && *hidden;

    if (survey.startCount == survey.startCapacity)
    {
        survey.startCapacity = survey.startCapacity * 2 + 8;
        survey.starts = (EncounterStart*)realloc(survey.starts, survey.startCapacity * sizeof(EncounterStart));
    }

    survey.starts[survey.startCount++] = start;
    fight.startCount++;
}

// This controller listens to combat start/end on one encounter and enter on
// its activation volume. Other scripts can control several unrelated fights.
static void encounterStarts(Survey& survey, Handlers& handlers)
{
    static Names scratch;

    for (uint32_t i = 0; i < survey.encounterCount; i++)
    {
        Encounter& fight = survey.encounters[i];
        fight.firstStart = survey.startCount;

        for (int32_t j = handlers.first(fight.handle); j >= 0; j = handlers.records[j].nextSource)
        {
            Handler& listener = handlers.records[j];

            if (listener.source != fight.handle || listener.event == enterEvent)
                continue;

            int32_t first = handlers.enterHeads[(uint32_t)listener.owner % handlers.count];

            if (first < 0)
                continue;

            Address script = component(survey.world, listener.owner, scriptKey, sizeof(ScriptComponent));
            scratch.reset();

            if (!script || strcmp(shortName(scriptPath(script, scratch)), "start_encounter_from_trigger"))
                continue;

            for (int32_t k = first; k >= 0; k = handlers.records[k].nextOwner)
            {
                Handler& enter = handlers.records[k];

                if (enter.owner == listener.owner)
                    addStart(survey, fight, enter.source);
            }
        }
    }
}

static int32_t compareJumps(LPCVOID first, LPCVOID second)
{
    JumpPoint& left = *(JumpPoint*)first;
    JumpPoint& right = *(JumpPoint*)second;

    if (left.development != right.development)
        return right.development - left.development;

    if (left.testing != right.testing)
        return right.testing - left.testing;

    int32_t order = strcmp(left.name, right.name);

    if (order)
        return order;

    return (left.handle > right.handle) - (left.handle < right.handle);
}

static int32_t compareEncounters(LPCVOID first, LPCVOID second)
{
    return (int32_t)((Encounter*)second)->remaining - (int32_t)((Encounter*)first)->remaining;
}

static int32_t linkRank(Key id)
{
    EventType* type = eventType(id);

    if (!type)
        return 2;

    return !type->movement;
}

Label JumpPoint::title()
{
    char* label = shortName(name);

    if (!*name)
        label = shortName(path);

    if (*label)
        return label;

    return formatLabel("Jump point %08X", (uint32_t)handle);
}

bool JumpPoint::matches(char* search, int32_t filter)
{
    if ((filter == 1 && !development) || (filter == 2 && !testing && !stateLink) || (filter == 3 && !startup))
        return false;

    return !*search || containsText(name, search) || containsText(path, search);
}

bool liveJump(Address world, Entity handle)
{
    Address row = component(world, handle, jumpKey, sizeof(JumpComponent));
    Names names;
    return row && *jumpName(*(JumpComponent*)row, names);
}

Layout identify(Address base, size_t size)
{
    for (uint32_t i = 0; i < _countof(worldSites); i++)
    {
        WorldSites& site = worldSites[i];

        if (size < site.activeView + sizeof(ActiveViewCode) ||
            memcmp((void*)(base + site.localBounds), boundsSignature, sizeof(boundsSignature)))
            continue;

        WorldInitCode* init = (WorldInitCode*)(base + site.worldInit);
        ActiveViewCode* view = (ActiveViewCode*)(base + site.activeView);

        if (memcmp(init->storeWorld, storeWorldOp, sizeof(storeWorldOp)) ||
            memcmp(init->storeNext, storeNextOp, sizeof(storeNextOp)) ||
            memcmp(view->testOrtho, testOrthoOp, sizeof(testOrthoOp)) || view->compare ||
            memcmp(view->loadOrtho, loadOrthoOp, sizeof(loadOrthoOp)) ||
            memcmp(view->loadPerspective, loadPerspectiveOp, sizeof(loadPerspectiveOp)) ||
            memcmp(view->select, selectViewOp, sizeof(selectViewOp)))
            continue;

        // Each displacement is relative to the start of the following instruction.
        Layout layout;
        layout.build = site.build;
        layout.worldSlot = (Address)init->storeNext + init->world;
        layout.perspective = (Address)view->select + view->perspective;
        layout.orthographic = (Address)view->loadPerspective + view->orthographic;
        layout.useOrtho = (Address)view->loadOrtho + view->flag;

        if (layout.worldSlot + sizeof(Address) != (Address)(init + 1) + init->next ||
            layout.perspective + viewStride != layout.orthographic)
            continue;

        if (layout.worldSlot - base <= size - 2 * sizeof(Address) &&
            layout.perspective - base <= size - viewStride - sizeof(Address) &&
            layout.orthographic - base <= size - viewStride - sizeof(Address) && layout.useOrtho - base < size)
            return layout;
    }

    return {};
}

Address Layout::world()
{
    WorldOwner* wrapper = *(WorldOwner**)worldSlot;

    if (!wrapper)
        return 0;

    return wrapper->world;
}

bool Layout::camera(Camera& camera)
{
    Address view = perspective;

    if (*(uint8_t*)useOrtho)
        view = orthographic;

    camera = ((ActiveView*)view)->camera;
    return camera.valid();
}

Address component(Address world, Entity handle, Key key, uint32_t stride)
{
    WorldData* data = (WorldData*)world;
    uint32_t slot = (uint32_t)handle;

    if (!world || slot >= data->slotCount)
        return 0;

    EntityLocation* locations = data->locations;

    if (!locations)
        return 0;

    EntityLocation location = locations[slot];
    uint16_t group = location.group;
    uint32_t row = location.row;

    if (group >= maxGroups || row >= data->rows[group])
        return 0;

    Address base = data->bases[group];

    if (!base || ((Entity*)(base + groupEntitiesOffset))[row] != handle)
        return 0;

    Group groupData{base, 0, data->descriptors[group]};
    Address column = groupData.column(key);

    if (!column)
        return 0;

    return column + (Address)row * stride;
}

float Trigger::distance(Vec3 eye)
{
    if (hasBox)
        return box.distance(eye);

    return (origin - eye).length();
}

Label Trigger::title()
{
    if (*loadField)
        return loadField;

    if (*name)
        return shortName(name);

    if (*script)
        return shortName(script);

    for (uint32_t i = 0; i < linkCount; i++)
    {
        char* label = shortName(links[i].script);

        if (!*label)
            label = shortName(links[i].ownerName);

        if (*label)
            return formatLabel("Linked: %s", label);
    }

    if (globalID)
        return formatLabel("ID %016llX", globalID);

    return formatLabel("Entity %016llX", handle);
}

char* Trigger::category()
{
    switch (hazard)
    {
    case Hazard::entityKill:
        return "Kill handler";
    case Hazard::enemyKill:
        return "Enemy kill handler";
    case Hazard::toxicSurface:
        return "Toxic surface";
    case Hazard::oobScript:
        return "OOB script";
    case Hazard::physicsOob:
        return "Physics OOB";
    case Hazard::nameHint:
        return "Hazard?";
    case Hazard::none:
        break;
    }

    if (*loadField)
        return "Load / stream link";

    if (loadHint && !strcmp(nativeType, "Transition"))
        return "Transition";

    if (loadHint)
        return "Load / stream?";

    bool enter = false;
    bool exit = false;

    for (uint32_t i = 0; i < linkCount; i++)
    {
        Link& link = links[i];
        enter |= link.event == enterEvent;
        exit |= link.event == exitEvent;
    }

    if (enter && exit)
        return "Enter / exit";

    if (enter)
        return "Enter";

    if (exit)
        return "Exit";

    if (!strcmp(nativeType, "Trigger") && (*script || linkCount))
        return "Script";

    return nativeType;
}

Label eventLabel(Key event)
{
    if (EventType* type = eventType(event))
        return type->label;

    return formatLabel("Event %08X", event);
}

bool Trigger::hasMovementEvent()
{
    for (uint32_t i = 0; i < linkCount; i++)
    {
        Link& link = links[i];
        EventType* type = eventType(link.event);

        if (type && type->movement)
            return true;
    }

    return false;
}

void Snapshot::matchLoads(LoadList& bindings)
{
    if (!bindings.count)
        return;

    for (uint32_t i = 0; i < triggerCount; i++)
    {
        Trigger& trigger = triggers[i];

        for (uint32_t j = 0; j < bindings.count; j++)
        {
            LoadBinding& binding = bindings.items[j];

            if (!binding.trigger || trigger.handle != binding.trigger)
                continue;

            for (uint32_t k = 0; k < trigger.linkCount; k++)
            {
                Link& link = trigger.links[k];

                if (link.owner != binding.owner || (link.event != enterEvent && link.event != exitEvent))
                    continue;

                trigger.loadField = binding.field;
                trigger.loadHint = true;
                break;
            }

            if (*trigger.loadField)
                break;
        }
    }
}

char* TriggerTags::type()
{
    if (transition)
        return "Transition";

    if (lookAt)
        return "Look at";

    if (lineOfSight)
        return "Line of sight";

    if (visibility)
        return "Visibility";

    if (collision)
        return "Collision";

    return nullptr;
}

void capture(Snapshot& result, Layout& layout, CaptureFlags flags)
{
    result.world = 0;
    result.hasTriggers = flags.triggers;
    result.triggerCount = 0;
    result.eventsAvailable = false;
    result.names.reset();
    result.loadQueries.count = 0;
    result.survey.reset();

    Survey* survey = nullptr;

    if (flags.encounters || flags.jumps || flags.fights)
        survey = &result.survey;

    if (!flags.triggers && !survey)
        return;

    if (flags.camera)
        result.eye = flags.camera->position();

    Address world = layout.world();

    if (!world)
        return;

    WorldData* data = (WorldData*)world;

    if (!data->registry)
        return;

    uint32_t count = data->registry->groupCount;

    if (!count || count > maxGroups)
        return;

    // Only the engine update walks live groups. Streaming can replace both
    // the row storage and column offsets between updates.
    static Group groups[maxGroups];
    Address* bases = data->bases;
    uint32_t* rows = data->rows;
    Descriptor* descriptors = data->descriptors;
    Entity avatar = 0;

    for (uint32_t i = 0; i < count; i++)
    {
        Group& group = groups[i];
        group.rows = 0;

        if (!bases[i] || !rows[i] || rows[i] > 65536)
            continue;

        group = {bases[i], rows[i], descriptors[i]};

        if (!flags.triggers)
            continue;

        Descriptor& desc = group.descriptor;
        group.tags.scan(desc.allKeys, desc.allCount, nullptr);

        if (desc.offsets)
            group.tags.scan(desc.dataKeys, desc.dataCount, desc.offsets);

        if (!avatar && group.tags.avatar)
            avatar = *(Entity*)(group.base + groupEntitiesOffset);
    }

    result.world = world;

    EntityLocation* locations = data->locations;
    uint64_t slots = data->slotCount;
    static Handlers handlers;
    handlers.count = 0;
    result.eventsAvailable = (flags.triggers || flags.jumps || flags.encounters) &&
        collectHandlers(data, handlers, flags.encounters);

    uint32_t linkCount = 0;

    if (flags.triggers && result.listenerCapacity < handlers.count)
    {
        result.listenerCapacity = handlers.capacity;
        result.listeners = (Link*)realloc(result.listeners, result.listenerCapacity * sizeof(Link));
    }

    // Some directional events belong to entities without a trigger component.
    bool eventGroups[maxGroups];

    if (flags.triggers)
    {
        memset(eventGroups, 0, count);

        for (uint32_t i = 0; locations && i < handlers.count; i++)
        {
            Handler& handler = handlers.records[i];
            uint32_t slot = (uint32_t)handler.source;

            if (!handler.ref || slot >= slots || !eventType(handler.event))
                continue;

            uint16_t index = locations[slot].group;

            if (index < count)
                eventGroups[index] = true;
        }
    }

    for (uint32_t group = 0; group < count; group++)
    {
        Group& groupData = groups[group];

        if (!groupData.rows)
            continue;

        if (survey)
            surveyGroup(groupData, flags, *survey);

        if (!flags.triggers)
            continue;

        TriggerTags& tags = groupData.tags;
        char* nativeType = tags.type();
        bool native = nativeType || tags.volume || tags.oob;

        if (!native && !eventGroups[group])
            continue;

        Pose* poses = (Pose*)groupData.column(transformKey);

        if (!poses)
            continue;

        if (!nativeType)
            nativeType = "Trigger";

        Entity* entities = (Entity*)(groupData.base + groupEntitiesOffset);
        CollisionTemplate* collisions = (CollisionTemplate*)groupData.column(shapeKey);
        uint32_t* hideReasons = (uint32_t*)groupData.column(hideKey);
        uint64_t* ids = (uint64_t*)groupData.column(idKey);
        TriggerObjects* objects = (TriggerObjects*)groupData.column(objectKey);

        for (uint32_t i = 0; i < groupData.rows; i++)
        {
            if (!poses[i].valid() || entities[i] == UINT64_MAX || (hideReasons && hideReasons[i] && !flags.showHidden))
                continue;

            int32_t first = handlers.first(entities[i]);

            if (!native)
            {
                bool event = false;

                for (int32_t j = first; j >= 0; j = handlers.records[j].nextSource)
                {
                    Handler& handler = handlers.records[j];

                    if (handler.source == entities[i] && eventType(handler.event))
                    {
                        event = true;
                        break;
                    }
                }

                if (!event)
                    continue;
            }

            Trigger trigger;
            trigger.handle = entities[i];
            trigger.origin = poses[i].position;

            if (ids)
                trigger.globalID = ids[i];

            if (hideReasons)
                trigger.hideReasons = hideReasons[i];

            trigger.nativeType = nativeType;
            trigger.inside = objects && containsAvatar(objects[i], avatar);

            if (collisions && collisions[i].shape)
            {
                Bounds bounds = collisions[i].shape->bounds;
                trigger.hasBox = bounds.valid();

                if (trigger.hasBox)
                    trigger.box = Box::from(poses[i], bounds);
            }

            // Don't resolve names, scripts or listeners for distant volumes.
            if (flags.camera)
            {
                trigger.captureDistance = trigger.distance(result.eye);

                if (trigger.captureDistance > flags.range && !trigger.inside)
                    continue;
            }

            Identity self = identity(groupData, i, result.names);
            trigger.name = self.name;
            trigger.script = self.script;
            NameHints hints = classify(trigger.handle, self.name, shortName(self.script));
            trigger.loadHint = tags.transition || hints.load;

            if (tags.oob)
                trigger.hazard = Hazard::physicsOob;
            else if (hints.hazard)
                trigger.hazard = Hazard::nameHint;

            if (first >= 0)
                trigger.links = result.listeners + linkCount;

            for (int32_t j = first; j >= 0; j = handlers.records[j].nextSource)
            {
                Handler& handler = handlers.records[j];

                if (handler.source != trigger.handle || linkCount >= handlers.count)
                    continue;

                Identity owner;

                if (!ownerIdentity(locations, slots, groups, count, handler.owner, result.names, owner))
                    continue;

                char* script = shortName(owner.script);
                loadQueries(result.loadQueries, handler.owner, script);
                Link link{handler.event, handler.owner, owner.script, owner.name};
                NameHints linked = classify(handler.owner, owner.name, script);
                trigger.loadHint |= linked.load;

                Hazard hazard = linkedHazard(link.event, script, linked.hazard);

                if (hazard > trigger.hazard)
                    trigger.hazard = hazard;

                // Stable movement-first order for the usually short listener list.
                int32_t rank = linkRank(link.event);
                uint32_t insert = trigger.linkCount++;

                while (insert && linkRank(trigger.links[insert - 1].event) > rank)
                {
                    trigger.links[insert] = trigger.links[insert - 1];
                    insert--;
                }

                trigger.links[insert] = link;
                linkCount++;
            }

            if (!native && !trigger.linkCount)
                continue;

            if (result.triggerCount == result.triggerCapacity)
            {
                result.triggerCapacity = result.triggerCapacity * 2 + 64;
                result.triggers = (Trigger*)realloc(result.triggers, result.triggerCapacity * sizeof(Trigger));
            }

            result.triggers[result.triggerCount++] = trigger;
        }
    }

    if (survey)
    {
        for (uint32_t i = 0; i < survey->jumpCount; i++)
        {
            JumpPoint& point = survey->jumps[i];

            for (int32_t j = handlers.first(point.handle); j >= 0; j = handlers.records[j].nextSource)
            {
                Handler& handler = handlers.records[j];

                if (handler.source != point.handle || handler.event != jumpCompletedKey)
                    continue;

                Identity owner;

                if (!ownerIdentity(locations, slots, groups, count, handler.owner, survey->names, owner))
                    continue;

                char* script = shortName(owner.script);
                bool testing = !strcmp(script, "game_testing_jumppoint") || !strcmp(script, "debug_jp_cfd_start");
                point.testing |= testing;
                point.stateLink |=
                    testing || !strcmp(script, "facts_on_jumppoint") || !strcmp(script, "set_world_state");
            }
        }

        if (survey->jumpCount > 1)
            qsort(survey->jumps, survey->jumpCount, sizeof(JumpPoint), compareJumps);

        if (flags.fights && survey->encounterCount > 1)
            qsort(survey->encounters, survey->encounterCount, sizeof(Encounter), compareEncounters);

        survey->world = world;

        if (flags.encounters && handlers.count)
            encounterStarts(*survey, handlers);
    }

    if (layout.world() != world)
    {
        result.world = 0;
        result.triggerCount = 0;
        result.loadQueries.count = 0;

        if (survey)
            survey->reset();
    }
}
