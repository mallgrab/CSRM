#pragma once

#include "world.h"

enum class Surface
{
    fixed,
    moving,
    queryOnly
};

struct CollisionLine
{
    Vec3 from;
    Vec3 to;
    Surface surface{};
};

struct CollisionFrame
{
    Address world{};
    float range{};
    CollisionLine* lines{};
    uint32_t lineCount{};
    uint32_t shapes{};
    uint32_t skipped{};
    bool limited{};
    char* status{};

    ~CollisionFrame()
    {
        free(lines);
    }
};

// Called only on the game's update thread. No PhysX object escapes the scene lock.
void captureCollision(CollisionFrame& output, Address world, Vec3 eye, float range);
