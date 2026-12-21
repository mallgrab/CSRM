#pragma once

#include "world.h"

struct PlayerCommand
{
    enum Kind
    {
        save,
        load,
        toggleFlight
    } kind;

    uint32_t slot{};
};

struct PlayerQueue
{
    PlayerCommand items[32];
    uint32_t count{};

    void add(PlayerCommand command)
    {
        if (count < _countof(items))
            items[count++] = command;
    }
};

struct WarpRequest
{
    Address world{};
    Entity jump{}; // Zero requests a direct coordinate teleport.
    Vec3 position{};
    Entity gravity{};
};

struct Speed
{
    float horizontal{};
    float spatial{};
};

class Speedometer
{
    Address world{};
    Entity player{};
    Vec3 previous{};

  public:
    Speed sample(Address activeWorld, Entity avatar, Vec3 position, Vec3 upAxis, float seconds, bool flying = false);
};

struct PlayerStats
{
    Address world{};
    Vec3 position;
    bool hasPosition{};
    Speed speed;
    char mode[64]{};
    uint32_t savedSlots{};
    Entity gravity{};
};

struct FlightInput
{
    float right{};
    float up{};
    float forward{};
    float seconds{};
    bool fast{};
    bool leftMouse{};
    bool rightMouse{};
    Vec3 upAxis{0, 1, 0};
};

struct Location
{
    Pose camera; // Camera quaternion, with the player's world position.
    Vec3 look;   // Also restore the game camera controller's look direction.
    Entity gravity{}; // Active anomaly. UINT64_MAX is normal gravity; zero means unavailable.
};

struct PlayerAccess
{
    virtual ~PlayerAccess() = default;
    virtual bool readLocation(Location& location) = 0;
    virtual Entity gravity() = 0;
    virtual bool restoreGravity(Entity anomaly) = 0;
    virtual bool teleport(Vec3 position) = 0;
    virtual bool restoreCamera(Location& location) = 0;
    virtual void stopBodies() = 0;
};

class PlayerControls
{
    Location slots[4]{};
    uint32_t savedMask{};
    Address world{};
    Entity player{};
    Vec3 anchor;
    bool hovering{};

  public:
    bool flying()
    {
        return hovering;
    }

    Vec3 flightPosition()
    {
        return anchor;
    }

    uint32_t occupied();
    void reset(Address currentWorld, Entity currentPlayer);
    Label update(PlayerAccess& access, PlayerQueue& commands, FlightInput input, bool canFly);
};
