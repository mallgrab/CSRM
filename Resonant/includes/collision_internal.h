#pragma once

#include "collision.h"
#include <windows.h>
#include <PxPhysicsAPI.h>

enum CollisionLimits : uint32_t
{
    maxLines = 24000,
    maxShapes = 2048,
    maxTriangles = 12000,
    edgePrimeA = 0x9E3779B1u,
    edgePrimeB = 0x85EBCA77u,
};

struct PhysicsApi
{
    using GetPhysics = physx::PxPhysics& (PX_CALL_CONV *)();
    using MeshOverlap = physx::PxU32 (*)(physx::PxGeometry&, physx::PxTransform&, physx::PxTriangleMeshGeometry&,
        physx::PxTransform&, physx::PxU32*, physx::PxU32, physx::PxU32, bool&, physx::PxGeometryQueryFlags);
    using HeightOverlap = physx::PxU32 (*)(physx::PxGeometry&, physx::PxTransform&, physx::PxHeightFieldGeometry&,
        physx::PxTransform&, physx::PxU32*, physx::PxU32, physx::PxU32, bool&, physx::PxGeometryQueryFlags);
    using MeshTriangle = void (*)(physx::PxTriangleMeshGeometry&, physx::PxTransform&, physx::PxTriangleID,
        physx::PxTriangle&, physx::PxU32*, physx::PxU32*);
    using HeightTriangle = void (*)(physx::PxHeightFieldGeometry&, physx::PxTransform&, physx::PxTriangleID,
        physx::PxTriangle&, physx::PxU32*, physx::PxU32*);

    GetPhysics physics{};
    MeshOverlap meshOverlap{};
    HeightOverlap heightOverlap{};
    MeshTriangle meshTriangle{};
    HeightTriangle heightTriangle{};

    PhysicsApi();
};

// Each query visits at most three edges per triangle. Tag the fixed hash
// table by shape so small meshes don't need a full table clear.
struct MeshScratch
{
    physx::PxU32 faces[maxTriangles];
    physx::PxOverlapHit hits[maxShapes];

    uint64_t edges[65536];
    uint32_t stamps[65536]{};
    uint32_t stamp{};

    void beginShape()
    {
        stamp++;

        if (!stamp)
        {
            memset(stamps, 0, sizeof(stamps));
            stamp++;
        }
    }

    bool add(physx::PxU32 first, physx::PxU32 second)
    {
        if (first > second)
        {
            physx::PxU32 temp = first;
            first = second;
            second = temp;
        }

        uint64_t key = ((uint64_t)first << 32) | second;
        uint32_t slot = (first * edgePrimeA + second * edgePrimeB) >> 16;

        while (stamps[slot] == stamp)
        {
            if (edges[slot] == key)
                return false;

            slot = (slot + 1) & 65535;
        }

        edges[slot] = key;
        stamps[slot] = stamp;
        return true;
    }
};

class Collector
{
    CollisionFrame& out;
    PhysicsApi& api;
    physx::PxSphereGeometry sphere;
    physx::PxTransform center;

    MeshScratch& scratch;
    Surface surface{};

    void line(physx::PxVec3 first, physx::PxVec3 second);
    void edge(physx::PxU32 firstIndex, physx::PxU32 secondIndex, physx::PxVec3 first, physx::PxVec3 second);
    uint32_t overlap(physx::PxGeometry& geometry, physx::PxTransform& pose, bool mesh);
    void triangles(physx::PxGeometry& geometry, physx::PxTransform& pose);
    void convex(physx::PxConvexMeshGeometry& geometry, physx::PxTransform& pose);
    void roundShape(physx::PxTransform& pose, float radius, float halfLength);
    void shape(physx::PxOverlapHit& hit);

  public:
    Collector(CollisionFrame& output, PhysicsApi& sdk, Vec3 eye, MeshScratch& buffers);
    void collect(physx::PxPhysics& physics);
};
