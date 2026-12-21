#pragma once

#include "world.h"

struct WorldSites
{
    char* build;
    uint32_t worldInit;
    uint32_t activeView;
    uint32_t localBounds;
};

struct EventType
{
    Key id;
    char* label;
    bool movement;
};

// RVAs of instructions, not data. Resolve the RIP-relative operands only
// after the world, camera and collision code agree on a known build.
inline WorldSites worldSites[] = {
    {"Original", 0x1AC54AB, 0x1BA8240, 0x1A13EE4},
    {"1.4.2", 0x1AEC07B, 0x1BCEFD0, 0x1A3A7F4},
    {"1.5.0", 0x1B484CB, 0x1C2CC70, 0x1A95A84},
};

#pragma pack(push, 1)
struct WorldInitCode
{
    uint8_t storeWorld[3];
    int32_t world;
    uint8_t storeNext[3];
    int32_t next;
};

struct ActiveViewCode
{
    uint8_t testOrtho[2];
    int32_t flag;
    uint8_t compare;
    uint8_t loadOrtho[3];
    int32_t orthographic;
    uint8_t loadPerspective[3];
    int32_t perspective;
    uint8_t select[5];
};
#pragma pack(pop)

inline uint8_t storeWorldOp[] = {0x48, 0x89, 0x05};
inline uint8_t storeNextOp[] = {0x48, 0x89, 0x0D};
inline uint8_t testOrthoOp[] = {0x80, 0x3D};
inline uint8_t loadOrthoOp[] = {0x48, 0x8D, 0x0D};
inline uint8_t loadPerspectiveOp[] = {0x48, 0x8D, 0x05};
inline uint8_t selectViewOp[] = {0x48, 0x0F, 0x45, 0xC1, 0xC3};

enum WorldKey : uint32_t
{
    luaEventsKey = 0xAE0B93BAu,         // coregame::env::LuaEvents
    activeAvatarKey = 0x750A6230u,      // coregame::component::ActiveAvatar
    lookAtTriggerKey = 0x28BB8277u,     // coregame::component::LookAtTrigger
    losTriggerKey = 0x1221F8FDu,        // coregame::component::LOSTrigger
    visibilityTriggerKey = 0x73BAFBC5u, // coregame::component::VisibilityTrigger
    collisionTriggerKey = 0xD1FD8057u,  // coregame::component::CollisionTrigger
    engineTriggerKey = 0x1D283FA1u,     // coregame::component::Trigger
    jumpCompletedKey = 0x847F285Bu,     // jump_point_jump_completed
    enterEvent = 0x30DAB912u,
    exitEvent = 0x11D0DAE4u,
    triggerKey = 0x6D14AE32, // content::TriggerComponent (authored key)
    transitionKey = 0xF9A33F38,
    outOfBoundsKey = 0x9FCBAF15,
    transformKey = 0x6CFBB2A9u, // coregame::component::WorldTransformReadOnly
    scriptKey = 0xBA0A2498u,    // coregame::component::LuaScript
    nameKey = 0x0BCA075Du,      // coregame::component::DebugName
    hideKey = 0xED87AC3Bu,      // coregame::component::HideReason
    objectKey = 0xBB558037u,    // coregame::component::TriggerObjects
    shapeKey = 0xA5581AB7u,     // coregame::component::CollisionTemplate
    idKey = 0x58372DC9u,        // coregame::component::GlobalID
    spawnKey = 0x7C255FB2,      // contentgame::EncounterSpawnPointComponent
    encounterKey = 0x7087A9B2u, // heron::encounter::component::EncounterData
};

inline EventType eventTypes[] = {
    {enterEvent, "Enter", true},
    {exitEvent, "Exit", true},
    {0x22D080A9u, "Enter front", true},
    {0xDED7B15Du, "Enter back", true},
    {0xDF1EBD31u, "Exit front", true},
    {0x6FFD0765u, "Exit back", true},
    {0x48A62D96u, "Visible", false},
    {0xFCD48E4Fu, "Invisible", false},
    {0xB4409A5Eu, "Center visible", false},
    {0x81B4A6C9u, "Center hidden", false},
    {0x0CCA85AAu, "On screen", false},
    {0x05D995EEu, "Off screen", false},
};

inline uint8_t boundsSignature[] = {0x48, 0x8B, 0x07, 0x48, 0x8B, 0xCE, 0xC5, 0xC8, 0x57, 0xF6, 0xC5, 0xFA, 0x11,
    0x74, 0x24, 0x20, 0xC5, 0x78, 0x10, 0xA0, 0x30, 0x01, 0, 0, 0xC5, 0x7B, 0x10, 0x80, 0x40, 0x01, 0, 0};

enum WorldLayout : uint32_t
{
    maxGroups = 8192,
    groupEntitiesOffset = 16,
    jumpUnitsMask = 0xFFFFFFu,
    jumpExtendedBias = 0x7C00,
    viewStride = 736,
};

// Tags live in allKeys. Only components with data have a matching column offset.
struct Descriptor
{
    Key* allKeys;
    Key* dataKeys;
    uint32_t* offsets;
    uint32_t allCount;
    uint32_t dataCount;
};

struct TriggerTags
{
    bool avatar;
    bool volume;
    bool oob;
    bool transition;
    bool lookAt;
    bool lineOfSight;
    bool visibility;
    bool collision;

    void scan(Key* keys, uint32_t count, uint32_t* offsets);
    char* type();
};

struct Group
{
    Address base;
    uint32_t rows;
    Descriptor descriptor;
    TriggerTags tags;

    Address column(Key key);
};

struct LoadController
{
    char* script;
    char* fields[5];
};

struct GameString
{
    char* data;
    size_t length;
};

struct ArrayHeader
{
    Address data;
    uint32_t count;
    uint32_t capacity;
};

struct WorldRegistry
{
    uint8_t padding[8];
    uint32_t groupCount;
};

struct EntityVersion
{
    uint32_t generation;
    uint32_t unused;
};

struct EntityLocation
{
    uint16_t group;
    uint16_t unused;
    uint32_t row;
};

struct WorldData
{
    uint8_t padding0[0x50];
    Address bases[maxGroups];
    uint8_t padding1[0x10448 - 0x50 - sizeof(bases)];
    uint32_t rows[maxGroups];
    Descriptor descriptors[maxGroups];
    uint8_t padding2[0x58478 - 0x18448 - sizeof(descriptors)];
    WorldRegistry* registry;
    uint8_t padding3[0x584E8 - 0x58480];
    EntityVersion* versions;
    uint8_t padding4[0x58510 - 0x584F0];
    uint64_t slotCount;
    uint8_t padding5[0x58530 - 0x58518];
    EntityLocation* locations;
    uint8_t padding6[0x585B0 - 0x58538];
    Key* environmentKeys;
    uint32_t environmentCount;
    uint32_t unused;
    Address* environmentValues;
};

struct WorldOwner
{
    uint8_t padding[8];
    Address world;
};

struct ActiveView
{
    uint8_t padding[8];
    Camera camera;
};

struct EventTable
{
    uint8_t padding[96];
    ArrayHeader active;
    ArrayHeader holes;
};

struct ScriptPath
{
    uint8_t padding[40];
    GameString text;
};

struct ScriptResource
{
    uint8_t padding[88];
    ScriptPath* path;
};

struct ScriptComponent
{
    ScriptResource* resource;
    int32_t state;
    uint8_t padding[12];
};

struct JumpComponent
{
    uint8_t padding0[8];
    uint8_t startup;
    uint8_t padding1[3];
    uint32_t storage;
    uint32_t length;
    char name[16];
    uint8_t development;
    uint8_t padding2[3];
};

struct EncounterComponent
{
    uint8_t padding0[8];
    uint32_t waves;
    uint8_t padding1[20];
    ArrayHeader enemies[2];
    uint8_t padding2[24];
    uint32_t current;
    uint8_t padding3[292];
};

struct ShapeData
{
    uint8_t padding[304];
    Bounds bounds;
};

struct Handler
{
    Key event;
    int32_t ref;
    int32_t nextSource;
    int32_t nextOwner;
    Entity source;
    Entity owner;
};

struct CollisionTemplate
{
    ShapeData* shape;
    char rest[80];
};

struct TriggerObjects
{
    ArrayHeader current;
    char rest[272];
};

struct Handlers
{
    Handler* records{};
    int32_t* heads{};
    uint32_t count{};
    uint32_t capacity{};

    ~Handlers();
    int32_t first(Entity source);
};

struct Identity
{
    char* name = "";
    char* script = "";
};

struct NameHints
{
    bool load;
    bool hazard;
};

struct CachedHints
{
    char name[128];
    char script[64];
    NameHints hints;
};

struct WaveEntry
{
    uint32_t unused[3];
    uint32_t remaining;
};
