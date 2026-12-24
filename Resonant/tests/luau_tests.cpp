#include "gameplay.h"
#include "world_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int32_t depth = 3;
static Entity avatar = ((Entity)31001005 << 32) | 25;
static Entity destination = ((Entity)71723456 << 32) | 173;
static char* pending;
static Entity pushed;
static int32_t queries;
static int32_t jumps;
static bool available;
static bool reject;
static float upVector[4] = {-2,0,0,0};

static void check(bool result, char* description)
{
    if (result)
        return;

    printf("Unexpected %s\n", description);
    exit(1);
}

static int32_t getTop(Lua*)
{
    return depth;
}

static void setTop(Lua*, int32_t top)
{
    depth = top;
}

static int32_t getField(Lua*, int32_t index, char* name)
{
    if (!strcmp(name, "_MODULES") || !strcmp(name, "heron"))
    {
        depth++;
        return luaTableType;
    }

    check(index == luaGlobals || index == 6, "lookup table");
    pending = name;
    pushed = 0;
    depth++;
    return luaFunctionType;
}

static int32_t getType(Lua*, int32_t index)
{
    check(index == -1, "type index");
    if (!strcmp(pending, "nl_query_with_tags"))
        return luaTableType;

    return 1;
}

static Entity readEntity(Lua*, int32_t index, int32_t tag)
{
    if (index == -1 && tag == luaEntityTag)
        return destination;

    check(index == depth && tag == 1, "player tag or index");
    return avatar;
}

static void pushEntity(Lua*, Entity handle, int32_t tag)
{
    check(tag == 1, "destination tag");
    pushed = handle;
    depth++;
}

static void pushPlayer(Lua*, int32_t index)
{
    if (index == 8 && depth == 9)
    {
        pushEntity(nullptr, destination, luaEntityTag);
        return;
    }

    check(index == 4 && depth == 5, "world axis must be read from the player");
    pushed = avatar;
    depth++;
}

static float* readVector(Lua*, int32_t index)
{
    check(index == -1 && depth == 5, "world axis result index");
    return upVector;
}

static int32_t getBoolean(Lua*, int32_t index)
{
    check(index == -1, "jump eligibility index");
    return available;
}

static void pushEye(Lua*, float x, float y, float z, float w)
{
    check(!x && !y && !z && !w, "enemy query origin");
    depth++;
}

static void pushRange(Lua*, double range)
{
    check(range == 15 || range == 2, "enemy query range");
    depth++;
}

static void pushTag(Lua*, char* name, size_t length)
{
    check(!strcmp(name, "enemy") && length == 5, "enemy tag");
    depth++;
}

static int32_t getItem(Lua*, int32_t list, int32_t index)
{
    check(list == 7 && depth == list, "enemy list stack");
    depth++;

    if (index == 1)
        return 2;

    return 0;
}

static double readStat(Lua*, int32_t index, int32_t* ok)
{
    check(index == -1 && depth == 9, "enemy result");
    *ok = 1;

    if (!strcmp(pending, "health"))
        return 0.75;

    if (!strcmp(pending, "health_max"))
        return 400;

    check(!strcmp(pending, "get_npc_level"), "enemy level");
    return 4;
}

static int32_t call(Lua*, int32_t args, int32_t results, int32_t error)
{
    check(!error, "callback error handler");
    depth += results - args - 1;

    if (!strcmp(pending, "nl_game_loading") || !strcmp(pending, "nl_query_with_tags"))
        return 0;

    if (results == 1 && depth == 9)
    {
        check(args == 1 && pushed == destination, "enemy stat arguments");
        return 0;
    }

    if (!strcmp(pending, "nl_player"))
    {
        check(!args && results == 1, "player arguments");
        return 0;
    }

    if (!strcmp(pending, "nl_world_axis_y"))
    {
        check(args == 1 && results == 1 && pushed == avatar, "player up arguments");
        return reject;
    }

    check(args == 1 && pushed == destination, "64-bit destination handle");

    if (!strcmp(pending, "nl_is_jump_point"))
    {
        check(results == 1, "eligibility results");
        queries++;
        return 0;
    }

    check(!strcmp(pending, "nl_game_jump_to") && !results && available, "jump request");
    jumps++;
    return reject;
}

static void checkEnemies(Lua& lua)
{
    static WorldData world{};
    EntityLocation locations[180]{};
    world.locations = locations;
    world.slotCount = _countof(locations);
    uint64_t storage[32]{};
    Key keys[] = {transformKey, idKey, hideKey, nameKey, scriptKey};
    uint32_t offsets[] = {32, 64, 72, 80, 96};
    world.descriptors[0] = {nullptr, keys, offsets, 0, _countof(keys)};
    world.bases[0] = (Address)storage;
    world.rows[0] = 1;
    storage[2] = destination;
    *(Pose*)&storage[4] = {{}, 1, {0, 1, 5}};
    storage[8] = 42;
    char path[] = "scripts/soldier_script.luau";
    ScriptPath scriptPath{};
    scriptPath.text = {path, sizeof(path) - 1};
    ScriptResource resource{};
    resource.path = &scriptPath;
    *(GameString*)&storage[10] = {"<unknown>", 9};
    ((ScriptComponent*)&storage[12])->resource = &resource;

    Survey survey;
    survey.world = (Address)&world;
    GamePlayer player(&lua, false, true);
    player.readEnemies(survey, {}, 15);
    check(survey.enemyCount == 1 && depth == 6, "enemy count or stack");
    Enemy& enemy = survey.enemies[0];
    path[8] = 'X';
    check(enemy.handle == destination && enemy.globalID == 42 && enemy.health == 0.75f &&
        enemy.maximum == 400 && enemy.level == 4 && !strcmp(enemy.name, "soldier") &&
        !strcmp(enemy.script, "soldier_script"), "enemy data or copied script name");

    survey.enemyCount = 0;
    player.readEnemies(survey, {}, 2);
    storage[9] = hiddenByScript;
    player.readEnemies(survey, {}, 15);
    check(!survey.enemyCount && depth == 6, "distant or hidden enemy");
}

static void checkGravity(GamePlayer& player, Lua& lua)
{
    static WorldData world{};
    ScriptContext context{&world};
    lua.context = &context;
    EntityLocation rows[180]{};
    world.locations = rows;
    world.slotCount = _countof(rows);
    uint8_t avatars[512]{};
    uint8_t volumes[128]{};
    Key playerKeys[] = {0x4BFF44F4,0x441BA2F5};
    uint32_t offsets[] = {64,256};
    Key volumeKey = 0x920EBB97;
    uint32_t volumeOffset = 64;

    world.bases[0] = (Address)avatars;
    world.bases[1] = (Address)volumes;
    world.rows[0] = 2;
    world.rows[1] = 1;
    world.descriptors[0] = {nullptr,playerKeys,offsets,0,2};
    world.descriptors[1] = {nullptr,&volumeKey,&volumeOffset,0,1};
    rows[(uint32_t)avatar].row = 1;
    rows[(uint32_t)destination].group = 1;
    *(Entity*)(avatars+24) = avatar;
    *(Entity*)(volumes+16) = destination;
    Entity* current = (Entity*)(avatars+64+80);
    uint8_t* request = avatars+256+36;
    *current = UINT64_MAX;
    memset(request, 0xDC, 36);
    request[8]=0;
    check(player.gravity()==UINT64_MAX, "normal gravity sentinel");
    check(player.restoreGravity(UINT64_MAX) && !request[8],"redundant reset");
    check(player.restoreGravity(destination),"valid anomaly restoration");
    check(request[8]==1 && request[9]==14 && *(Entity*)(request+12)==destination &&
          *(float*)(request+20)==0 && request[24]==1 && *(uint64_t*)(request+28)==0,
          "native immediate transition ABI");
    check(request[7]==0xDC && !request[36] && *current==UINT64_MAX,
          "active state, neighboring request or unrelated fields changed");
    *current = destination;
    request[8]=0;
    check(player.gravity()==destination && player.restoreGravity(UINT64_MAX) && request[8]==1 &&
          *(Entity*)(request+12)==UINT64_MAX,"exit shifted gravity");
    request[8]=0;
    *current=UINT64_MAX;
    *(Entity*)(volumes+16) = destination + (1ull<<32);
    check(!player.restoreGravity(destination) && !request[8],"stale anomaly generation");
    world.descriptors[0].dataCount=1;
    check(!player.restoreGravity(UINT64_MAX) && !request[8], "unavailable transition component");
    lua.context=nullptr;
}

int32_t main()
{
    vm.getTop = getTop;
    vm.setTop = setTop;
    vm.getField = getField;
    vm.type = getType;
    vm.toTaggedEntity = readEntity;
    vm.pushTaggedEntity = pushEntity;
    vm.pushValue = pushPlayer;
    vm.toVector = readVector;
    vm.toBoolean = getBoolean;
    vm.protectedCall = call;
    vm.pushString = pushTag;
    vm.pushNumber = pushRange;
    vm.pushVector = pushEye;
    vm.getArrayItem = getItem;
    vm.toNumber = readStat;

    Lua lua{};
    checkEnemies(lua);

    {
        GamePlayer player(&lua, false, false);
        check(player.handle == avatar && depth == 4, "player handle or depth");
        Vec3 up = player.upAxis();
        check(up.x == -1 && up.y == 0 && up.z == 0 && depth == 4, "sideways player axis and normalization");
        upVector[0] = 0;
        upVector[2] = 1;
        check(player.upAxis().z == 1 && depth == 4, "wall change or stale cached up");
        upVector[2] = 0;
        check(player.upAxis().y == 1 && depth == 4, "zero-length up fallback");
        reject = true;
        check(player.upAxis().y == 1 && depth == 4, "unavailable up fallback");
        reject = false;
        check(!player.jumpTo(destination) && jumps == 0 && depth == 4, "unavailable destination");

        available = true;
        reject = true;
        check(!player.jumpTo(destination) && jumps == 1 && depth == 4, "rejected jump");

        reject = false;
        check(player.jumpTo(destination) && jumps == 2 && depth == 4, "accepted jump");
        checkGravity(player,lua);
    }

    check(depth == 3 && queries == 3, "stack restoration or validation count");
    return 0;
}
