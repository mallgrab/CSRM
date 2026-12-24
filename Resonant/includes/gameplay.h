#pragma once

#include "luau.h"
#include "player.h"
#include <windows.h>

struct GravityPlayerData
{
    Entity active;
    uint8_t padding[72];
};

// heron.force_immediate_player_gravity_anomaly_transition(target, true).
#pragma pack(push, 4)
struct GravityPlayerRequest
{
    enum : uint8_t
    {
        immediate = 0x0E
    };

    uint64_t other;
    uint8_t pending;
    uint8_t flags;
    uint16_t padding;
    Entity target;
    float duration;
    uint8_t hasDuration;
    uint8_t unused[3];
    uint64_t extraOption;
};
#pragma pack(pop)

struct RestoreStack
{
    Lua* lua;
    int32_t saved = vm.getTop(lua);

    ~RestoreStack()
    {
        vm.setTop(lua, saved);
    }
};

class GamePlayer final : public PlayerAccess
{
    Lua* lua;
    RestoreStack restore;
    int32_t player{};
    int32_t camera{};
    int32_t heron{};

    bool getVector(int32_t table, char* name, int32_t object, Vec3& xyz, float* scalar = nullptr);
    bool setVector(int32_t table, char* name, int32_t object, Vec3 xyz, float scalar = 0);
    float enemyStat(int32_t entity, char* name);

  public:
    Entity handle{};

    explicit GamePlayer(Lua* state, bool needCamera, bool needModule);
    bool position(Vec3& value);
    Vec3 upAxis();
    void readMode(PlayerStats& stats);
    void readEnemies(Survey& survey, Vec3 eye, float range);
    float timeStep(float fallback);
    bool loading();
    bool jumpTo(Entity target);
    bool readLocation(Location& location) override;
    Entity gravity() override;
    bool restoreGravity(Entity anomaly) override;
    bool teleport(Vec3 position) override;
    bool restoreCamera(Location& location) override;
    void stopBodies() override;
};

bool installFlightHook(Address site, Layout& layout);
void releaseFlight();
void gameplayTick(Lua* lua, Layout& layout, Address world, HWND window);
