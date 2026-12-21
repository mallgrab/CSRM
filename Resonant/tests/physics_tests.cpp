#include <algorithm>
#include <array>
#include <memory>
#include <span>
#include <string_view>
#include <wrl/client.h>
#include <vector>
// Standalone SDK test. Creates its own tiny scene; no game or rendering process.
#include "collision.h"

#include <windows.h>
#include <PxPhysicsAPI.h>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
using namespace physx;


struct Errors final : PxErrorCallback {
    void reportError(PxErrorCode::Enum, const char* text, const char*, int) override {
        std::cerr << text << '\n';
    }
};
struct Dispatcher final : PxCpuDispatcher {
    void submitTask(PxBaseTask& task) override { task.run(); task.release(); }
    uint32_t getWorkerCount() const override { return 1; }
};
template<class Fn>
Fn load(const wchar_t* dll, const char* name) {
    const auto module = LoadLibraryExW(dll,nullptr,LOAD_LIBRARY_SEARCH_USER_DIRS | LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto proc = module ? GetProcAddress(module,name) : nullptr;
    if (!proc) throw std::runtime_error(name);
    return reinterpret_cast<Fn>(proc);
}
void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}
void run() {
    const auto foundation = load<decltype(&PxCreateFoundation)>(L"PhysXFoundation_64.dll","PxCreateFoundation");
    const auto physics = load<decltype(&PxCreatePhysics)>(L"PhysX_64.dll","PxCreatePhysics");
    using Cook = PxTriangleMesh* (*)(const PxCookingParams&, const PxTriangleMeshDesc&,
                                    PxInsertionCallback&, PxTriangleMeshCookingResult::Enum*);
    const auto cook = load<Cook>(L"PhysXCooking_64.dll","PxCreateTriangleMesh");
    PxDefaultAllocator allocator;
    Errors errors;
    Dispatcher cpu;
    const PxTolerancesScale scale;
    auto* f = foundation(PX_PHYSICS_VERSION,allocator,errors);
    require(f,"Physics foundation");
    auto* sdk = physics(PX_PHYSICS_VERSION,*f,scale,false,nullptr,nullptr);
    require(sdk,"Physics SDK");
    PxSceneDesc desc(scale);
    desc.cpuDispatcher = &cpu;
    desc.filterShader = [](PxFilterObjectAttributes,PxFilterData,PxFilterObjectAttributes,PxFilterData,
                           PxPairFlags&,const void*,PxU32) -> PxFilterFlags { return PxFilterFlag::eSUPPRESS; };
    auto* scene = sdk->createScene(desc);
    require(scene,"Scene");
    auto* material = sdk->createMaterial(.4f,.3f,.1f);
    auto add = [&](const PxGeometry& geometry, PxVec3 position, bool moving, bool trigger = false) {
        const auto flags = PxShapeFlag::eSCENE_QUERY_SHAPE |
            (trigger ? PxShapeFlag::eTRIGGER_SHAPE : PxShapeFlag::eSIMULATION_SHAPE);
        auto* shape = sdk->createShape(geometry,*material,true,flags);
        require(shape,"Shape");
        PxRigidActor* actor;
        if (moving) actor = sdk->createRigidDynamic(PxTransform(position));
        else actor = sdk->createRigidStatic(PxTransform(position));
        require(actor && actor->attachShape(*shape),"Attach");
        scene->addActor(*actor);
        shape->release();
        return actor;
    };
    add(PxBoxGeometry(1,1,1),{3,0,0},false);
    add(PxBoxGeometry(1,1,1),{30,0,0},false);
    add(PxSphereGeometry(1),{0,0,0},false,true);
    auto* capsule = add(PxCapsuleGeometry(.5f,1),{-2,0,0},true);
    const PxVec3 vertices[] = {{0,0,0},{1,0,0},{1,0,1},{0,0,1},{50,0,0},{55,0,0},{55,0,5}};
    const PxU32 indices[] = {0,2,1, 0,3,2, 4,6,5};
    PxTriangleMeshDesc meshDesc;
    meshDesc.points.data = vertices;
    meshDesc.points.count = PxU32(std::size(vertices));
    meshDesc.points.stride = sizeof(PxVec3);
    meshDesc.triangles.data = indices;
    meshDesc.triangles.count = 3;
    meshDesc.triangles.stride = 3*sizeof(PxU32);
    auto* mesh = cook(PxCookingParams(scale),meshDesc,sdk->getPhysicsInsertionCallback(),nullptr);
    require(mesh,"Cook mesh");
    add(PxTriangleMeshGeometry(mesh,PxMeshScale(2.f)),{0,2,0},false);
    CollisionFrame frame;
    captureCollision(frame,1,{0,0,0},5);
    require(!frame.status,frame.status ? frame.status : "Physics unavailable");
    require(frame.shapes == 3 && !frame.skipped && !frame.limited,"Wrong shape selection");
    unsigned moving{}, floor{}, box{};
    for (const auto& line : std::span(frame.lines,frame.lineCount)) {
        if (line.surface == Surface::moving) ++moving;
        else if (line.from.y == 2 && line.to.y == 2) {
            require(line.from.x <= 2 && line.to.x <= 2,"Out-of-range mesh triangle");
            ++floor;
        } else ++box;
    }
    require(moving && box == 12 && floor == 5,"Missing collision edges or duplicate triangle edges");
    capsule->setGlobalPose(PxTransform(PxVec3{30,0,0}));
    captureCollision(frame,1,{0,0,0},5);
    require(frame.shapes==2 && frame.lineCount==17,"Previous moving shape survived the next sample");
    captureCollision(frame,1,{30,0,0},2);
    require(frame.shapes==2 && frame.lineCount==12+moving,"Query did not follow camera and moving capsule");
    std::cout << "PhysX: box, capsule and cooked mesh OK; trigger and distant faces excluded\n";
    scene->release();
    material->release();
    mesh->release();
    sdk->release();
    f->release();
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    // Physics and Cooking delay-load Common after LoadLibraryEx returns.
    if (argc != 2 || !SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_USER_DIRS | LOAD_LIBRARY_SEARCH_SYSTEM32) ||
        !AddDllDirectory(std::filesystem::absolute(argv[1]).c_str())) return 2;
    try { run(); }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
