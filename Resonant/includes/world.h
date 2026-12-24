#pragma once

#include "geometry.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

using Address = uint64_t;
using Entity = uint64_t;
using Key = uint32_t;

struct Label
{
    char text[320]{};

    Label() = default;

    Label(char* value)
    {
        snprintf(text, sizeof(text), "%s", value);
    }
};

Label formatLabel(char* format, ...);

struct NamePage
{
    NamePage* next;
    uint32_t used;
    char text[16384];
};

struct Names
{
    NamePage* first{};
    NamePage* current{};

    ~Names();
    void reset();
    char* store(char* text, size_t length);
};

struct Layout
{
    char* build{};
    Address worldSlot{};
    Address perspective{};
    Address orthographic{};
    Address useOrtho{};

    Address world();
    bool camera(Camera& camera);
};

Layout identify(Address base, size_t imageSize);

struct Link
{
    Key event{};
    Entity owner{};
    char* script = "";
    char* ownerName = "";
};

enum class Hazard
{
    none,
    nameHint,
    physicsOob,
    oobScript,
    toxicSurface,
    enemyKill,
    entityKill
};

enum HideReason : uint32_t
{
    hiddenByScript = 2 // nl_hide sets this bit; nl_show clears it.
};

struct Trigger
{
    Entity handle{};
    uint64_t globalID{};
    char* name = "";
    char* script = "";
    Vec3 origin;
    Box box;
    float captureDistance{-1}; // Reusable while the camera is still at the sampled eye.
    Link* links{};
    uint32_t linkCount{};
    uint32_t hideReasons{};
    char* nativeType = "Trigger";
    char* loadField = "";
    Hazard hazard{};
    bool hasBox{};
    bool inside{};
    bool loadHint{};

    float distance(Vec3 eye);
    bool hasMovementEvent();
    char* category();
    Label title();
};

struct LoadBinding
{
    Entity owner{};
    char* field{};
    Entity trigger{};
};

struct LoadList
{
    LoadBinding* items{};
    uint32_t count{};
    uint32_t capacity{};

    ~LoadList();
    void add(Entity owner, char* field);
};

struct JumpPoint
{
    Entity handle{};
    char* name = "";
    char* path = "";
    Vec3 position;
    bool development{};
    bool startup{};
    bool testing{};
    bool stateLink{};
    bool hasPosition{};

    Label title();
    bool matches(char* search, int32_t filter);
};

struct SpawnPoint
{
    Vec3 position;
    char* name = "";
};

struct Enemy
{
    Entity handle{};
    uint64_t globalID{};
    uint32_t group{};
    Vec3 position;
    char* name = "";
    char* script = "";
    float health{-1};
    float maximum{};
    int32_t level{-1};
};

struct Encounter
{
    Entity handle{};
    char* name = "";
    uint32_t wave{};
    uint32_t waves{};
    uint32_t remaining{};
};

struct Survey
{
    Address world{};
    Names names;
    JumpPoint* jumps{};
    SpawnPoint* spawns{};
    Enemy* enemies{};
    Encounter* encounters{};
    uint32_t jumpCount{};
    uint32_t spawnCount{};
    uint32_t enemyCount{};
    uint32_t encounterCount{};
    uint32_t jumpCapacity{};
    uint32_t spawnCapacity{};
    uint32_t enemyCapacity{};
    uint32_t encounterCapacity{};

    void reset();
    bool readEnemy(Enemy& enemy, Vec3 eye, float range);
    ~Survey();
};

struct CaptureFlags
{
    bool triggers{true};
    bool jumps{};
    bool spawns{};
    bool fights{};
    Camera* camera{};
    float range{};
    bool showHidden{true};
    bool enemies{};
};

struct Snapshot
{
    Address world{};
    bool hasTriggers{};
    bool eventsAvailable{};
    Vec3 eye;
    Names names;
    Link* listeners{};
    uint32_t listenerCapacity{};
    Trigger* triggers{};
    uint32_t triggerCount{};
    uint32_t triggerCapacity{};
    LoadList loadQueries;
    Survey survey;

    ~Snapshot();
    void matchLoads(LoadList& bindings);
};

void capture(Snapshot& result, Layout& layout, CaptureFlags flags = {});
Address component(Address world, Entity handle, Key key, uint32_t stride);
enum PlayerComponent : uint32_t
{
    controllerStride = 32,
    teleportedStride = 1,
    controllerKey = 0x9B382C56,
    teleportedKey = 0xC55AE319,
    playerAnomalyKey = 0x4BFF44F4,
    anomalyRequestKey = 0x441BA2F5,
    anomalyKey = 0x920EBB97,
    anomalyStride = 48,
    jumpKey = 0x79B14CE7,
};
bool liveJump(Address world, Entity handle);
char* scriptPath(Address script, Names& names);
Label eventLabel(Key event);
char* shortName(char* path);
bool endsWith(char* text, char* suffix);
