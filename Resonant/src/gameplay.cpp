#include "gameplay.h"
#include "panels.h"
#include "resonant_imgui.h"

#include <safetyhook.hpp>

static PlayerControls controls;
static Speedometer meter;
static SafetyHookMid flightHook;
static Layout flightLayout{};
static volatile Address flyingController{};
static volatile Address flyingWorld{};
static volatile Entity flyingPlayer{};

// CharacterController_Move reads the collision flag into CL immediately
// before testing the keyframe flags. Only change that invocation's register;
// no permanent controller flags or shared physics filters are modified.
static void onMove(SafetyHookContext& regs)
{
    Address controller = flyingController;

    if (!controller || regs.rsi + regs.r15 != controller)
        return;

    Address world = flyingWorld;

    if (flightLayout.world() == world &&
        component(world, flyingPlayer, controllerKey, controllerStride) == controller)
        regs.rcx = 0;
}

bool GamePlayer::getVector(int32_t table, char* name, int32_t object, Vec3& xyz, float* scalar)
{
    RestoreStack stack{lua};

    if (!table || vm.getField(lua, table, name) != luaFunctionType)
        return false;

    if (object)
        vm.pushValue(lua, object);

    if (luaPcall(lua, (int32_t)(object != 0), 1))
        return false;

    float* value = vm.toVector(lua, -1);

    if (!value)
        return false;

    xyz = {value[0], value[1], value[2]};

    if (scalar)
        *scalar = value[3];

    return xyz.valid();
}

bool GamePlayer::setVector(int32_t table, char* name, int32_t object, Vec3 xyz, float scalar)
{
    RestoreStack stack{lua};

    if (!table || vm.getField(lua, table, name) != luaFunctionType)
        return false;

    if (object)
        vm.pushValue(lua, object);

    vm.pushVector(lua, xyz.x, xyz.y, xyz.z, scalar);
    return luaPcall(lua, 1 + (int32_t)(object != 0), 0) == 0;
}

GamePlayer::GamePlayer(Lua* state, bool needCamera, bool needModule) : lua(state), restore{state}
{
    if (vm.getField(lua, luaGlobals, "nl_player") != luaFunctionType || luaPcall(lua, 0, 1) || vm.type(lua, -1) <= 0)
        return;

    player = vm.getTop(lua);
    handle = vm.toTaggedEntity(lua, player, luaEntityTag);

    if (!handle)
        return;

    if (needCamera && vm.getField(lua, luaGlobals, "nl_camera") == luaFunctionType)
    {
        vm.pushString(lua, "player", 6);

        if (!luaPcall(lua, 1, 1) && vm.type(lua, -1) > 0)
            camera = vm.getTop(lua);
    }

    if (!camera)
        vm.setTop(lua, player);

    if (!needModule)
        return;

    if (vm.getField(lua, luaRegistry, "_MODULES") == luaTableType && vm.getField(lua, -1, "heron") == luaTableType)
    {
        heron = vm.getTop(lua);
        return;
    }

    if (camera)
        vm.setTop(lua, camera);
    else
        vm.setTop(lua, player);

    if (vm.getField(lua, luaGlobals, "require") != luaFunctionType)
        return;

    vm.pushString(lua, "heron", 5);

    if (!luaPcall(lua, 1, 1) && vm.type(lua, -1) == luaTableType)
        heron = vm.getTop(lua);
}

bool GamePlayer::position(Vec3& value)
{
    return handle && getVector(luaGlobals, "nl_world_position", player, value);
}

Vec3 GamePlayer::upAxis()
{
    // The gravity footstep system uses the player's Y axis, independent of camera pitch.
    Vec3 axis;

    if (getVector(luaGlobals, "nl_world_axis_y", player, axis) && axis.dot(axis) > 0.0001f)
        return axis * (1.f / axis.length());

    return {0, 1, 0};
}

void GamePlayer::readMode(PlayerStats& stats)
{
    RestoreStack stack{lua};

    if (!heron || vm.getField(lua, heron, "get_current_player_mode") != luaFunctionType || luaPcall(lua, 0, 1) ||
        vm.type(lua, -1) != luaStringType)
        return;

    char* text = vm.toString(lua, -1, nullptr);

    if (text)
        snprintf(stats.mode, sizeof(stats.mode), "%s", text);
}

float GamePlayer::enemyStat(int32_t entity, char* name)
{
    RestoreStack stack{lua};

    if (vm.getField(lua, heron, name) != luaFunctionType)
        return -1;

    vm.pushValue(lua, entity);

    if (luaPcall(lua, 1, 1))
        return -1;

    int32_t ok = 0;
    double value = vm.toNumber(lua, -1, &ok);

    if (!ok || !isfinite(value))
        return -1;

    return (float)value;
}

void GamePlayer::readEnemies(Survey& survey, Vec3 eye, float range)
{
    RestoreStack stack{lua};

    if (!heron || loading() || vm.getField(lua, luaGlobals, "nl_query_with_tags") != luaFunctionType)
        return;

    vm.pushVector(lua, eye.x, eye.y, eye.z, 0);
    vm.pushNumber(lua, range);
    vm.pushString(lua, "enemy", 5);

    if (luaPcall(lua, 3, 1) || vm.type(lua, -1) != luaTableType)
        return;

    int32_t list = vm.getTop(lua);

    for (int32_t i = 1;; i++)
    {
        vm.setTop(lua, list);

        if (vm.getArrayItem(lua, list, i) <= 0)
            break;

        Enemy enemy;
        enemy.handle = vm.toTaggedEntity(lua, -1, luaEntityTag);

        if (!enemy.handle || enemy.handle == handle || !survey.readEnemy(enemy, eye, range))
            continue;

        int32_t entity = vm.getTop(lua);
        enemy.health = enemyStat(entity, "health");

        if (enemy.health == 0)
            continue;

        enemy.maximum = enemyStat(entity, "health_max");
        enemy.level = (int32_t)enemyStat(entity, "get_npc_level");

        if (survey.enemyCount == survey.enemyCapacity)
        {
            survey.enemyCapacity = survey.enemyCapacity * 2 + 16;
            survey.enemies = (Enemy*)realloc(survey.enemies, survey.enemyCapacity * sizeof(Enemy));
        }

        survey.enemies[survey.enemyCount++] = enemy;
    }
}

float GamePlayer::timeStep(float fallback)
{
    RestoreStack stack{lua};

    if (vm.getField(lua, luaGlobals, "nl_delta_time") != luaFunctionType || luaPcall(lua, 0, 1))
        return fallback;

    int32_t ok = 0;
    double dt = vm.toNumber(lua, -1, &ok);

    if (ok && isfinite(dt))
        return (float)dt;

    return fallback;
}

bool GamePlayer::loading()
{
    RestoreStack stack{lua};
    return vm.getField(lua, luaGlobals, "nl_game_loading") == luaFunctionType && !luaPcall(lua, 0, 1) &&
           luaFlag(lua, -1);
}

bool GamePlayer::jumpTo(Entity target)
{
    RestoreStack stack{lua};

    if (vm.getField(lua, luaGlobals, "nl_is_jump_point") != luaFunctionType)
        return false;

    vm.pushTaggedEntity(lua, target, luaEntityTag);

    if (luaPcall(lua, 1, 1) || !luaFlag(lua, -1) || vm.getField(lua, luaGlobals, "nl_game_jump_to") != luaFunctionType)
        return false;

    vm.pushTaggedEntity(lua, target, luaEntityTag);
    return luaPcall(lua, 1, 0) == 0; // Default streaming and jump-completed handlers.
}

bool GamePlayer::readLocation(Location& location)
{
    Pose& pose = location.camera;

    if (!camera || !getVector(luaGlobals, "nl_world_position", player, pose.position) ||
        !getVector(luaGlobals, "nl_world_rotation", camera, pose.q, &pose.w) || !pose.valid())
        return false;

    if (!getVector(heron, "camera_look_direction", 0, location.look) || location.look.length() < 0.001f)
        location.look = pose.rotate({0, 0, 1});

    return true;
}

Entity GamePlayer::gravity()
{
    Address world = (Address)lua->context->world;
    GravityPlayerData* data = (GravityPlayerData*)component(world, handle, playerAnomalyKey, sizeof(GravityPlayerData));

    if (!data)
        return 0;

    return data->active;
}

bool GamePlayer::restoreGravity(Entity anomaly)
{
    Address world = (Address)lua->context->world;

    if (!anomaly || (anomaly != UINT64_MAX && !component(world, anomaly, anomalyKey, anomalyStride)))
        return false;

    GravityPlayerRequest* request =
        (GravityPlayerRequest*)component(world, handle, anomalyRequestKey, sizeof(GravityPlayerRequest));

    if (!request)
        return false;

    if (!request->pending && gravity() == anomaly)
        return true;

    // Let the game's transition system update movement, camera and enter/exit
    // events together. An empty target explicitly returns to normal gravity.
    request->target = anomaly;
    request->flags = GravityPlayerRequest::immediate;
    request->duration = 0;
    request->hasDuration = 1;
    request->extraOption = 0;
    request->pending = 1;
    return true;
}

bool GamePlayer::teleport(Vec3 position)
{
    RestoreStack stack{lua};

    // nl_teleport consumes the just-written pose, updates previous transforms
    // and marks Teleported for the movement model and character controller.
    if (vm.getField(lua, luaGlobals, "nl_teleport") != luaFunctionType ||
        !setVector(luaGlobals, "nl_world_position", player, position))
        return false;

    vm.pushValue(lua, player);
    return luaPcall(lua, 1, 0) == 0;
}

bool GamePlayer::restoreCamera(Location& location)
{
    bool aimed = setVector(heron, "camera_look_direction", 0, location.look);
    return camera && setVector(luaGlobals, "nl_world_rotation", camera, location.camera.q, location.camera.w) &&
           aimed;
}

void GamePlayer::stopBodies()
{
    // Teleported resets controller motion. A player can also have a
    // physics body group; velocity setters require body IDs, not entities.
    RestoreStack stack{lua};

    if (vm.getField(lua, luaGlobals, "nl_has_physics") != luaFunctionType)
        return;

    vm.pushValue(lua, player);

    if (luaPcall(lua, 1, 1) || !luaFlag(lua, -1))
        return;

    for (int32_t i = 0; i < 128; i++)
    {
        RestoreStack iteration{lua};

        if (vm.getField(lua, luaGlobals, "nl_body_at_index") != luaFunctionType)
            break;

        vm.pushValue(lua, player);
        vm.pushNumber(lua, i);

        if (luaPcall(lua, 2, 1) || vm.type(lua, -1) <= 0)
            break;

        int32_t body = vm.getTop(lua);

        if (vm.getField(lua, luaGlobals, "nl_body_is_static") != luaFunctionType)
            break;

        vm.pushValue(lua, body);

        if (luaPcall(lua, 1, 1) || luaFlag(lua, -1))
            continue;

        setVector(luaGlobals, "nl_body_linear_velocity", body, {});
    }
}

static bool down(int32_t key)
{
    return GetAsyncKeyState(key) < 0;
}

static FlightInput movement(HWND window, bool toolsOpen, float dt)
{
    if (toolsOpen || GetForegroundWindow() != window || down(VK_CONTROL) || down(VK_MENU))
        return {};

    float right = (float)(down('D') - down('A'));
    float up = (float)(down('E') - down('Q'));
    float forward = (float)(down('W') - down('S'));

    return {right, up, forward, dt, down(VK_SHIFT), down(VK_LBUTTON), down(VK_RBUTTON)};
}

static Label warpPlayer(GamePlayer& player, Address world, WarpRequest& warp, bool nativeJump)
{
    if (warp.world != world)
        return "Destination expired";

    if (warp.jump && (!nativeJump || !liveJump(world, warp.jump)))
        return "Jump point no longer available";

    if (!warp.jump && (!warp.position.valid() || !component(world, player.handle, teleportedKey, teleportedStride)))
        return "Position unavailable";

    // Drop the hover anchor before streaming can move the player.
    controls.reset(world, 0);
    flyingController = 0;

    if (warp.jump)
    {
        if (player.jumpTo(warp.jump))
            return "Jump requested";

        return "Game rejected jump point";
    }

    Entity gravity = warp.gravity;

    if (!gravity)
        gravity = player.gravity();

    if (!player.teleport(warp.position))
        return "Could not teleport player";

    player.stopBodies();

    if (gravity && !player.restoreGravity(gravity))
        return "Warped to coordinates - gravity unavailable";

    return "Warped to coordinates";
}

static Label movePlayer(GamePlayer& player, Address world, PlayerQueue& commands, FlightInput input)
{
    if (!component(world, player.handle, teleportedKey, teleportedStride))
    {
        controls.reset(world, 0);
        return "Player unavailable";
    }

    Address controller = component(world, player.handle, controllerKey, controllerStride);
    Label notice = controls.update(player, commands, input, flightHook && controller);

    if (controls.flying())
    {
        flyingPlayer = player.handle;
        flyingWorld = world;
        flyingController = controller;
    }

    return notice;
}

static void pilot(Lua* lua, Address world, HWND window, bool open, float dt, PlayerQueue& commands, WarpRequest* warp,
    bool nativeJump, bool speed, bool fight)
{
    static Entity previousPlayer{};
    static PlayerStats stats;
    bool active = commands.count || controls.flying();
    GamePlayer player(lua, active, active || fight);

    if (previousPlayer != player.handle || stats.world != world)
    {
        stats = {};
        stats.world = world;
        previousPlayer = player.handle;
        meter = {};
    }

    controls.reset(world, player.handle);
    FlightInput input;
    Label notice;
    stats.mode[0] = 0;
    stats.gravity = 0;

    if (!player.handle || player.loading())
    {
        controls.reset(world, 0);
        stats.hasPosition = false;

        if (active || warp)
            notice = "Player unavailable while loading";
    }
    else
    {
        if (speed || controls.flying())
            dt = player.timeStep(dt);

        if (fight)
            player.readMode(stats);

        if (active && !warp)
            input = movement(window, open, dt);

        if (speed || input.up)
            input.upAxis = player.upAxis();

        if (warp)
            notice = warpPlayer(player, world, *warp, nativeJump);

        if (!warp && active)
            notice = movePlayer(player, world, commands, input);

        stats.hasPosition = controls.flying();

        if (stats.hasPosition)
            stats.position = controls.flightPosition();

        if (!stats.hasPosition && !warp && (speed || open))
            stats.hasPosition = player.position(stats.position);

        if (open && stats.hasPosition)
            stats.gravity = player.gravity();
    }

    if (!stats.hasPosition || warp)
        meter = {};

    for (uint32_t i = 0; i < commands.count; i++)
        if (commands.items[i].kind == PlayerCommand::load)
            meter = {};

    stats.speed = {};

    if (speed && stats.hasPosition)
        stats.speed = meter.sample(world, player.handle, stats.position, input.upAxis, dt, controls.flying());

    stats.savedSlots = controls.occupied();

    if (!controls.flying())
        flyingController = 0;

    ScopedLock lock(mod.mutex);

    if (mod.resetPlayer)
    {
        flyingController = 0;
        return;
    }

    mod.stats = stats;
    mod.noclip = controls.flying();

    if (*notice.text)
        mod.notify(notice);
}

void releaseFlight()
{
    flyingController = 0;
}

bool installFlightHook(Address site, Layout& layout)
{
    if (!site)
        return false;

    flightLayout = layout;
    flightHook = safetyhook::create_mid((void*)site, onMove);
    return (bool)flightHook;
}

void gameplayTick(Lua* lua, Layout& layout, Address world, HWND window)
{
    static double last = seconds();
    CollisionFrame* spare = nullptr;
    double now = seconds();
    float dt = (float)(now - last);
    last = now;

    PlayerQueue commands;
    bool open;
    bool nativeJump;
    bool speed;
    bool fight;
    WarpRequest request;
    float range{};

    {
        ScopedLock lock(mod.mutex);

        if (mod.resetPlayer)
        {
            controls.reset(0, 0);
            flyingController = 0;
            meter = {};
            mod.resetPlayer = false;
        }

        commands.count = mod.player.count;
        memcpy(commands.items, mod.player.items, commands.count * sizeof(PlayerCommand));
        mod.player.count = 0;
        open = mod.toolsVisible;
        request = mod.warp;
        mod.warp = {};
        nativeJump = mod.nativeJump;
        speed = mod.options.speedometer;
        fight = open && mod.options.fight && mod.panels.latest && mod.panels.latest->page == ToolPage::combat;

        if (mod.options.collision)
        {
            range = collisionRanges[mod.options.collisionRange];
            spare = mod.collision.writable();
        }

        CollisionFrame* previous = mod.collision.latest;

        if (!range || (previous && (previous->world != world || previous->range != range)))
            mod.collision.latest = nullptr;
    }

    WarpRequest* warp = nullptr;

    if (request.world)
        warp = &request;

    if (!speed)
        meter = {};

    if (commands.count || controls.flying() || speed || open || warp)
        pilot(lua, world, window, open, dt, commands, warp, nativeJump, speed, fight);

    if (!spare)
        return;

    // Sample on every simulation step, never from the DXGI thread. Reuse a
    // retired buffer only once the renderer has finished reading its lines.
    Camera camera;

    if (layout.camera(camera))
        captureCollision(*spare, world, camera.position(), range);
    else
        spare = nullptr;

    ScopedLock lock(mod.mutex);

    if (!mod.resetPlayer && mod.options.collision && collisionRanges[mod.options.collisionRange] == range)
        mod.collision.latest = spare;
}
