#include "collision_internal.h"
#include <winver.h>

static bool compatible(HMODULE module)
{
    wchar_t file[MAX_PATH];

    if (!module || !GetModuleFileNameW(module, file, MAX_PATH))
        return false;

    DWORD size = GetFileVersionInfoSizeW(file, nullptr);

    if (!size || size > INT_MAX)
        return false;

    void* bytes = malloc(size);
    VS_FIXEDFILEINFO* info{};
    UINT length{};
    bool valid = GetFileVersionInfoW(file, 0, size, bytes) &&
                 VerQueryValueW(bytes, L"\\", (void**)&info, &length) && length >= sizeof(*info) &&
                 HIWORD(info->dwFileVersionMS) == PX_PHYSICS_VERSION_MAJOR &&
                 LOWORD(info->dwFileVersionMS) == PX_PHYSICS_VERSION_MINOR &&
                 HIWORD(info->dwFileVersionLS) == PX_PHYSICS_VERSION_BUGFIX;
    free(bytes);
    return valid;
}

// Bind only to the engine's existing SDK instance. The two overloaded mesh
// helpers have C++ exports; no PhysX import libraries or extra DLLs are needed.
PhysicsApi::PhysicsApi()
{
    HMODULE sdk = GetModuleHandleW(L"PhysX_64.dll");
    HMODULE common = GetModuleHandleW(L"PhysXCommon_64.dll");

    if (!compatible(sdk) || !compatible(common))
        return;

    physics = (GetPhysics)GetProcAddress(sdk, "PxGetPhysics");
    meshOverlap = (MeshOverlap)GetProcAddress(common,
        "?findOverlapTriangleMesh@PxMeshQuery@physx@@SAIAEBVPxGeometry@2@AEBV?$PxTransformT@M@2@"
        "AEBVPxTriangleMeshGeometry@2@1PEAIIIAEA_NV?$PxFlags@W4Enum@PxGeometryQueryFlag@physx@@I@2@@Z");

    heightOverlap = (HeightOverlap)GetProcAddress(common,
        "?findOverlapHeightField@PxMeshQuery@physx@@SAIAEBVPxGeometry@2@AEBV?$PxTransformT@M@2@"
        "AEBVPxHeightFieldGeometry@2@1PEAIIIAEA_NV?$PxFlags@W4Enum@PxGeometryQueryFlag@physx@@I@2@@Z");

    meshTriangle = (MeshTriangle)GetProcAddress(common,
        "?getTriangle@PxMeshQuery@physx@@SAXAEBVPxTriangleMeshGeometry@2@"
        "AEBV?$PxTransformT@M@2@IAEAVPxTriangle@2@PEAI3@Z");

    heightTriangle = (HeightTriangle)GetProcAddress(common,
        "?getTriangle@PxMeshQuery@physx@@SAXAEBVPxHeightFieldGeometry@2@"
        "AEBV?$PxTransformT@M@2@IAEAVPxTriangle@2@PEAI3@Z");
}

static Vec3 point(physx::PxVec3 pointValue)
{
    return {pointValue.x, pointValue.y, pointValue.z};
}

void Collector::line(physx::PxVec3 first, physx::PxVec3 second)
{
    if (out.lineCount >= maxLines)
    {
        out.limited = true;
        return;
    }

    if (point(first).valid() && point(second).valid())
        out.lines[out.lineCount++] = {point(first), point(second), surface};
}

void Collector::edge(physx::PxU32 firstIndex, physx::PxU32 secondIndex, physx::PxVec3 first, physx::PxVec3 second)
{
    if (scratch.add(firstIndex, secondIndex))
        line(first, second);
}

uint32_t Collector::overlap(physx::PxGeometry& geometry, physx::PxTransform& pose, bool mesh)
{
    if ((mesh && (!api.meshOverlap || !api.meshTriangle)) || (!mesh && (!api.heightOverlap || !api.heightTriangle)))
    {
        out.skipped++;
        return 0;
    }

    // Query the cooked spatial index. PhysX applies the mesh scale and pose.
    bool overflow = false;
    physx::PxU32 count;

    if (mesh)
        count = api.meshOverlap(sphere, center, (physx::PxTriangleMeshGeometry&)geometry, pose, scratch.faces,
            maxTriangles, 0, overflow, physx::PxGeometryQueryFlag::eDEFAULT);
    else
        count = api.heightOverlap(sphere, center, (physx::PxHeightFieldGeometry&)geometry, pose, scratch.faces,
            maxTriangles, 0, overflow, physx::PxGeometryQueryFlag::eDEFAULT);

    out.limited |= overflow;
    return count;
}

void Collector::triangles(physx::PxGeometry& geometry, physx::PxTransform& pose)
{
    bool mesh = geometry.getType() == physx::PxGeometryType::eTRIANGLEMESH;
    uint32_t count = overlap(geometry, pose, mesh);

    if (!count)
        return;

    scratch.beginShape();

    for (physx::PxU32 i = 0; i < count && out.lineCount < maxLines; i++)
    {
        physx::PxTriangle triangle;
        physx::PxU32 indices[3]{};

        if (mesh)
            api.meshTriangle(
                (physx::PxTriangleMeshGeometry&)geometry, pose, scratch.faces[i], triangle, indices, nullptr);
        else
            api.heightTriangle(
                (physx::PxHeightFieldGeometry&)geometry, pose, scratch.faces[i], triangle, indices, nullptr);

        for (uint32_t j = 0; j < 3; j++)
        {
            uint32_t next = (j + 1) % 3;
            edge(indices[j], indices[next], triangle.verts[j], triangle.verts[next]);
        }
    }
}

void Collector::convex(physx::PxConvexMeshGeometry& geometry, physx::PxTransform& pose)
{
    physx::PxConvexMesh* mesh = geometry.convexMesh;
    physx::PxVec3* vertices = (physx::PxVec3*)mesh->getVertices();
    uint8_t* indices = (uint8_t*)mesh->getIndexBuffer();

    scratch.beginShape();

    for (physx::PxU32 i = 0; i < mesh->getNbPolygons(); i++)
    {
        physx::PxHullPolygon face;

        if (!mesh->getPolygonData(i, face))
            continue;

        uint8_t* ids = indices + face.mIndexBase;

        for (uint32_t j = 0; j < face.mNbVerts; j++)
        {
            uint8_t first = ids[j], second = ids[(j + 1) % face.mNbVerts];
            edge(first, second, pose.transform(geometry.scale.transform(vertices[first])),
                pose.transform(geometry.scale.transform(vertices[second])));
        }
    }
}

void Collector::roundShape(physx::PxTransform& pose, float radius, float halfLength)
{
    // PhysX capsules run along local X. Draw the equators, hemisphere
    // meridians and four generators. Zero length gives a sphere.
    int32_t segments = 20;
    float step = 2 * physx::PxPi / segments;
    physx::PxVec3 axes[] = {physx::PxVec3(0, 1, 0), physx::PxVec3(0, 0, 1)};

    for (float side = -1; side <= 1; side += 2)
    {
        if (halfLength || side > 0)
        {
            physx::PxVec3 previous = pose.transform(physx::PxVec3(side * halfLength, radius, 0));

            for (int32_t i = 1; i <= segments; i++)
            {
                physx::PxVec3 next = pose.transform(
                    physx::PxVec3(side * halfLength, radius * cosf(i * step), radius * sinf(i * step)));
                line(previous, next);
                previous = next;
            }
        }

        for (uint32_t j = 0; j < _countof(axes); j++)
        {
            physx::PxVec3 axis = axes[j];
            physx::PxVec3 previous = pose.transform(axis * radius + physx::PxVec3(side * halfLength, 0, 0));

            for (int32_t i = 1; i <= segments / 2; i++)
            {
                physx::PxVec3 next =
                    pose.transform(axis * (radius * cosf(i * step)) +
                                   physx::PxVec3(side * (halfLength + radius * sinf(i * step)), 0, 0));
                line(previous, next);
                previous = next;
            }

            if (halfLength)
                line(pose.transform(axis * (side * radius) + physx::PxVec3(-halfLength, 0, 0)),
                    pose.transform(axis * (side * radius) + physx::PxVec3(halfLength, 0, 0)));
        }
    }
}

void Collector::shape(physx::PxOverlapHit& hit)
{
    if (!hit.actor || !hit.shape)
        return;

    physx::PxShapeFlags flags = hit.shape->getFlags();

    if (flags.isSet(physx::PxShapeFlag::eTRIGGER_SHAPE))
        return;

    surface = Surface::queryOnly;

    if (flags.isSet(physx::PxShapeFlag::eSIMULATION_SHAPE))
    {
        surface = Surface::moving;

        if (hit.actor->getType() == physx::PxActorType::eRIGID_STATIC)
            surface = Surface::fixed;
    }

    physx::PxTransform pose = hit.actor->getGlobalPose() * hit.shape->getLocalPose();

    if (!pose.isValid())
        return;

    physx::PxGeometry& geometry = (physx::PxGeometry&)hit.shape->getGeometry();

    uint32_t before = out.lineCount;

    switch (geometry.getType())
    {
    case physx::PxGeometryType::eTRIANGLEMESH:
    case physx::PxGeometryType::eHEIGHTFIELD:
        triangles(geometry, pose);
        break;
    case physx::PxGeometryType::eCONVEXMESH:
        convex((physx::PxConvexMeshGeometry&)geometry, pose);
        break;
    case physx::PxGeometryType::eBOX:
    {
        physx::PxVec3 halfExtents = ((physx::PxBoxGeometry&)geometry).halfExtents;
        physx::PxVec3 corners[8];

        for (int32_t index = 0; index < 8; index++)
        {
            physx::PxVec3 position = halfExtents;

            if (!(index & 1))
                position.x = -position.x;

            if (!(index & 2))
                position.y = -position.y;

            if (!(index & 4))
                position.z = -position.z;

            corners[index] = pose.transform(position);
        }

        for (int32_t i = 0; i < 8; i++)
            for (int32_t bit = 1; bit <= 4; bit <<= 1)
                if (!(i & bit))
                    line(corners[i], corners[i | bit]);
        break;
    }
    case physx::PxGeometryType::eSPHERE:
        roundShape(pose, ((physx::PxSphereGeometry&)geometry).radius, 0);
        break;
    case physx::PxGeometryType::eCAPSULE:
    {
        physx::PxCapsuleGeometry& capsule = (physx::PxCapsuleGeometry&)geometry;
        roundShape(pose, capsule.radius, capsule.halfHeight);
        break;
    }
    case physx::PxGeometryType::ePLANE:
    {
        physx::PxVec3 pointValue = pose.transformInv(center.p);

        float radius = sphere.radius;

        for (int32_t i = -10; i <= 10; i++)
        {
            float offset = radius * i / 10;
            line(pose.transform(physx::PxVec3{0, pointValue.y + offset, pointValue.z - radius}),
                pose.transform(physx::PxVec3{0, pointValue.y + offset, pointValue.z + radius}));
            line(pose.transform(physx::PxVec3{0, pointValue.y - radius, pointValue.z + offset}),
                pose.transform(physx::PxVec3{0, pointValue.y + radius, pointValue.z + offset}));
        }
        break;
    }
    default:
        out.skipped++;
        break;
    }

    if (out.lineCount > before)
        out.shapes++;
}

Collector::Collector(CollisionFrame& output, PhysicsApi& sdk, Vec3 eye, MeshScratch& buffers)
    : out(output), api(sdk), sphere(output.range), center(physx::PxVec3(eye.x, eye.y, eye.z)), scratch(buffers)
{
}

void Collector::collect(physx::PxPhysics& physics)
{
    physx::PxScene* scenes[16]{};

    uint32_t count = physics.getScenes(scenes, (physx::PxU32)_countof(scenes));

    if (!count)
    {
        out.status = "Waiting for physics";
        return;
    }

    if (!out.lines)
        out.lines = (CollisionLine*)malloc(sizeof(CollisionLine) * maxLines);

    physx::PxQueryFilterData filter;
    filter.flags |= physx::PxQueryFlag::eNO_BLOCK;

    for (uint32_t i = 0; i < count; i++)
    {
        physx::PxScene& scene = *scenes[i];
        physx::PxSceneReadLock lock(scene);
        physx::PxOverlapBuffer result(scratch.hits, maxShapes);
        scene.overlap(sphere, center, result, filter);
        out.limited |= result.getNbTouches() == maxShapes;

        for (uint32_t j = 0; j < result.getNbTouches(); j++)
        {
            shape(scratch.hits[j]);

            if (out.lineCount >= maxLines)
            {
                out.limited = true;
                return;
            }
        }
    }
}

void captureCollision(CollisionFrame& out, Address world, Vec3 eye, float range)
{
    static PhysicsApi api;
    static MeshScratch scratch; // The simulation thread owns scene queries.
    out.lineCount = 0;
    out.world = world;
    out.range = range;
    out.shapes = out.skipped = 0;
    out.limited = false;
    out.status = nullptr;

    if (!api.physics)
    {
        out.status = "Requires PhysX 5.6.1";
        return;
    }

    if (eye.valid() && range > 0)
        Collector(out, api, eye, scratch).collect(api.physics());
}
