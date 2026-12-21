#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <math.h>

struct Vec3
{
    float x{};
    float y{};
    float z{};

    Vec3 operator+(Vec3 other)
    {
        return {x + other.x, y + other.y, z + other.z};
    }

    Vec3 operator-(Vec3 other)
    {
        return {x - other.x, y - other.y, z - other.z};
    }

    Vec3 operator*(float factor)
    {
        return {x * factor, y * factor, z * factor};
    }

    float dot(Vec3 other)
    {
        return x * other.x + y * other.y + z * other.z;
    }

    Vec3 cross(Vec3 other)
    {
        return {y * other.z - z * other.y, z * other.x - x * other.z, x * other.y - y * other.x};
    }

    float length()
    {
        return sqrtf(dot(*this));
    }

    bool valid()
    {
        return dot(*this) < 1e14f;
    }
};

struct Pose
{
    Vec3 q;
    float w{1};
    Vec3 position;
    float pad{};

    bool valid()
    {
        return position.valid() && fabsf(q.dot(q) + w * w - 1.f) < 0.02f;
    }

    Vec3 rotate(Vec3 value)
    {
        Vec3 twiceCross = q.cross(value) * 2.f;
        return value + twiceCross * w + q.cross(twiceCross);
    }
};

struct Bounds
{
    Vec3 low;
    Vec3 high;

    bool valid()
    {
        return low.valid() && high.valid() && low.x <= high.x && low.y <= high.y && low.z <= high.z &&
               (high - low).length() > 0.001f;
    }
};

struct Box
{
    Vec3 center;
    Vec3 halfAxes[3];

    static Box from(Pose& pose, Bounds& bounds)
    {
        Vec3 half = (bounds.high - bounds.low) * 0.5f;
        return {pose.position + pose.rotate(bounds.low + half),
            {pose.rotate({half.x, 0, 0}), pose.rotate({0, half.y, 0}), pose.rotate({0, 0, half.z})}};
    }

    Vec3 corner(uint32_t index)
    {
        Vec3 point = center;

        for (uint32_t axis = 0; axis < 3; axis++)
        {
            if (index & (1u << axis))
                point = point + halfAxes[axis];
            else
                point = point - halfAxes[axis];
        }

        return point;
    }

    // Measure to the nearest point, so a large room is visible from inside it.
    float distance(Vec3 point)
    {
        Vec3 delta = point - center;

        for (uint32_t i = 0; i < 3; i++)
        {
            Vec3 axis = halfAxes[i];
            float size2 = axis.dot(axis);

            if (size2 > 0)
                delta = delta - axis * fminf(1.f, fmaxf(-1.f, delta.dot(axis) / size2));
        }

        return delta.length();
    }
};

struct Clip
{
    float x{};
    float y{};
    float w{};

    bool visible()
    {
        return w >= 0.03f && fabsf(x) <= w && fabsf(y) <= w;
    }
};

// Clip in homogeneous coordinates before dividing by w. Edges crossing the
// camera plane must be shortened, not discarded or reflected behind the eye.
inline bool clipEdge(Clip& from, Clip& to)
{
    float start = 0;
    float end = 1;
    float fromPlanes[] = {from.w - 0.03f, from.w + from.x, from.w - from.x, from.w + from.y, from.w - from.y};
    float toPlanes[] = {to.w - 0.03f, to.w + to.x, to.w - to.x, to.w + to.y, to.w - to.y};

    for (uint32_t i = 0; i < 5; i++)
    {
        float startDistance = fromPlanes[i];
        float endDistance = toPlanes[i];

        if (startDistance < 0 && endDistance < 0)
            return false;

        if (startDistance < 0)
            start = fmaxf(start, startDistance / (startDistance - endDistance));

        if (endDistance < 0)
            end = fminf(end, startDistance / (startDistance - endDistance));

        if (start > end)
            return false;
    }

    Clip delta = {to.x - from.x, to.y - from.y, to.w - from.w};

    if (end < 1.f)
        to = {from.x + end * delta.x, from.y + end * delta.y, from.w + end * delta.w};

    if (start > 0.f)
        from = {from.x + start * delta.x, from.y + start * delta.y, from.w + start * delta.w};

    return true;
}

// Contiguous doubles starting at active view +8. The game uses row vectors.
struct Camera
{
    double view[12]{};
    double pose[12]{};
    double projection[16]{};

    Vec3 position()
    {
        return {(float)pose[9], (float)pose[10], (float)pose[11]};
    }

    // Use zero for a direction so neither matrix translates a box's half axes.
    Clip project(Vec3 point, double weight = 1)
    {
        double local[3];

        for (int32_t i = 0; i < 3; i++)
            local[i] = point.x * view[i] + point.y * view[i + 3] + point.z * view[i + 6] + weight * view[i + 9];

        return {
            (float)(local[0] * projection[0] + local[1] * projection[4] + local[2] * projection[8] + weight * projection[12]),
            (float)(local[0] * projection[1] + local[1] * projection[5] + local[2] * projection[9] + weight * projection[13]),
            (float)(local[0] * projection[3] + local[1] * projection[7] + local[2] * projection[11] +
                    weight * projection[15])};
    }

    bool valid()
    {
        for (uint32_t i = 0; i < 12; i++)
            if (!(fabs(view[i]) < 1e8 && fabs(pose[i]) < 1e8))
                return false;

        for (uint32_t i = 0; i < 16; i++)
            if (!(fabs(projection[i]) < 1e8))
                return false;

        return position().valid() && projection[0] != 0 && projection[5] != 0 &&
               (projection[11] != 0 || projection[15] != 0);
    }
};
