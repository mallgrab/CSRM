#include <algorithm>
#include <array>
#include <memory>
#include <span>
#include <string_view>
#include <wrl/client.h>
#include <vector>
#include <windows.h>
#include "browse.h"
#include "player.h"
#include "runtime.h"
#include "renderer.h"
#include "resonant_imgui.h"
#include "world_internal.h"

#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>

namespace {


void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

// Raw instruction windows from the three CONTROLResonant .i64 files.
// Keep these independent of the production site table and relocate the
// samples so a detector that returns fixed virtual addresses fails here.
void signatures() {
    using namespace std::string_view_literals;
    struct Site { Address rva; std::string_view bytes; };
    struct Sample {
        Layout expected;
        size_t imageSize;
        Site world, camera, bounds;
    };
    constexpr auto bounds =
        "\x48\x8b\x07\x48\x8b\xce\xc5\xc8\x57\xf6\xc5\xfa\x11\x74\x24\x20"
        "\xc5\x78\x10\xa0\x30\x01\x00\x00\xc5\x7b\x10\x80\x40\x01\x00\x00"sv;
    constexpr Sample samples[] = {
        {{"Original", 0x5C20FE0, 0x5C2C020, 0x5C2C300, 0x5C2C5E9}, 0x6301000,
         {0x1AC54AB, "\x48\x89\x05\x2e\xbb\x15\x04\x48\x89\x0d\x2f\xbb\x15\x04"sv},
         {0x1BA8240, "\x80\x3d\xa2\x43\x08\x04\x00\x48\x8d\x0d\xb2\x40\x08\x04"
                     "\x48\x8d\x05\xcb\x3d\x08\x04\x48\x0f\x45\xc1\xc3"sv},
         {0x1A13EE4, bounds}},
        {{"1.4.2", 0x5C187B0, 0x5C23AC0, 0x5C23DA0, 0x5C23819}, 0x6301000,
         {0x1AEC07B, "\x48\x89\x05\x2e\xc7\x12\x04\x48\x89\x0d\x2f\xc7\x12\x04"sv},
         {0x1BCEFD0, "\x80\x3d\x42\x48\x05\x04\x00\x48\x8d\x0d\xc2\x4d\x05\x04"
                     "\x48\x8d\x05\xdb\x4a\x05\x04\x48\x0f\x45\xc1\xc3"sv},
         {0x1A3A7F4, bounds}},
        {{"1.5.0", 0x5EC14F0, 0x5ECC470, 0x5ECC750, 0x5ECCA39}, 0x65C3000,
         {0x1B484CB, "\x48\x89\x05\x1e\x90\x37\x04\x48\x89\x0d\x1f\x90\x37\x04"sv},
         {0x1C2CC70, "\x80\x3d\xc2\xfd\x29\x04\x00\x48\x8d\x0d\xd2\xfa\x29\x04"
                     "\x48\x8d\x05\xeb\xf7\x29\x04\x48\x0f\x45\xc1\xc3"sv},
         {0x1A95A84, bounds}},
    };
    for (const auto& sample : samples) {
        std::vector<char> image(sample.imageSize);
        const auto base = (Address)image.data();
        for (auto [rva, bytes] : {sample.world,sample.camera,sample.bounds})
            std::memcpy(image.data()+rva, bytes.data(), bytes.size());
        const auto actual = identify(base, sample.imageSize);
        const auto& expected = sample.expected;
        require(actual.build && !strcmp(actual.build,expected.build), "IDB sample: wrong game version");
        require(actual.worldSlot - base == expected.worldSlot &&
                actual.perspective - base == expected.perspective &&
                actual.orthographic - base == expected.orthographic &&
                actual.useOrtho - base == expected.useOrtho, "IDB sample: wrong resolved RVA");
        std::cout << "IDB " << expected.build << ": trigger bounds, world and camera OK\n";
    }
}

void runtimeSignatures() {
    using namespace std::string_view_literals;
    std::vector<char> bytes(0x6500000);
    auto base = (Address)bytes.data();
    std::vector<std::pair<Address,std::string_view>> windows;
    struct SplashSample {
        std::string_view version;
        unsigned rva, flag;
        std::string_view bytes;
    };
    SplashSample materials[] = {
        {"Original",0x3048600,0x5E77C58,"\x48\x83\xec\x28\x8b\x05\x4e\xf6\xe2\x02\x85\xc0\x75\x05\xe8\x2d\x19\x00\x00\x80"sv},
        {"1.4.2",0x3095D60,0x5E744B8,"\x48\x83\xec\x28\x8b\x05\x4e\xe7\xdd\x02\x85\xc0\x75\x05\xe8\x2d\x19\x00\x00\x80"sv},
        {"1.5.0",0x3148590,0x612BAE8,"\x48\x83\xec\x28\x8b\x05\x4e\x35\xfe\x02\x85\xc0\x75\x05\xe8\x2d\x19\x00\x00\x80"sv}
    };
    for (uint32_t i=0;i<3;i++) {
        SplashSample& sample=materials[i];
        char* version=(char*)sample.version.data();
        memcpy(bytes.data()+sample.rva,sample.bytes.data(),sample.bytes.size());
        Address target=materialMode(base,version);
        require(target==base+sample.flag,"incorrect fullbright mode address");
        MaterialView material{(LONG*)target};
        *(LONG*)target=7;
        material.setFullbright(true);
        material.setFullbright(true);
        require(material.fullbright() && *(LONG*)target==16,"wrong diffuse color view");
        material.setFullbright(false);
        require(*(LONG*)target==7,"material mode not restored");
        material.setFullbright(true);
        *(LONG*)target=3;
        material.setFullbright(false);
        require(*(LONG*)target==3,"external mode overwritten");
        bytes[sample.rva+6]^=8;
        require(!materialMode(base,version),"wrong material operand accepted");
        bytes[sample.rva+6]^=8;
        bytes[sample.rva+10]^=1;
        require(!materialMode(base,version),"wrong material opcode accepted");
    }
    constexpr SplashSample splash[] = {
        {"Original",0x3D3626,0x5C288B9,"\x80\x3d\x8c\x52\x85\x05\x00\x75\x1f\x80\x3d\x03\x4b\x85\x05\x00\x75\x16\x48\x8b\x15"sv},
        {"1.4.2",0x3EF916,0x5C1E479,"\x80\x3d\x5c\xeb\x82\x05\x00\x75\x1f\x80\x3d\xb3\xe9\x82\x05\x00\x75\x16\x48\x8b\x15"sv},
        {"1.5.0",0x4133C6,0x5EC8DB9,"\x80\x3d\xec\x59\xab\x05\x00\x75\x1f\x80\x3d\x63\x52\xab\x05\x00\x75\x16\x48\x8b\x15"sv}
    };
    for (const auto& sample : splash) {
        std::string code(sample.bytes);
        std::memcpy(bytes.data()+sample.rva,code.data(),code.size());
        const auto site = splashSite(base,(char*)sample.version.data());
        require(site.check && site.check == base+sample.rva &&
                site.current == base+sample.flag,"wrong startup splash flag");
        bytes[sample.rva+2] ^= 1;
        require(!splashSite(base,(char*)sample.version.data()).check,"unexpected splash target accepted");
    }
    struct Sample {
        std::string_view version;
        unsigned tick, loader, script, top, entity, call, branch;
        std::string_view tickBytes, loaderBytes;
    };
    constexpr Sample samples[] = {
        {"Original",0x19B4C40,0x19FEAB0,0x1A216F0,0x2C4D010,0x2C4E410,0x2C4FC90,0x1B990BE,
         "\x48\x8b\x4d\x08\xe8\x87\x53\x05\x00\x90\x49\x8b\xce\xe8\xbe\x83\x29\x01\x90"sv,
         "\x48\x83\xec\x28\x45\x33\xc0\x33\xd2\xe8\xd2\x07\x25\x01"sv},
        {"1.4.2",0x19DB550,0x1A253C0,0x1A48000,0x2C97F90,0x2C99390,0x2C9AC10,0x1BBFE4E,
         "\x48\x8b\x4d\x08\xe8\x87\x53\x05\x00\x90\x49\x8b\xce\xe8\x2e\xca\x2b\x01\x90"sv,
         "\x48\x83\xec\x28\x45\x33\xc0\x33\xd2\xe8\x42\x4e\x27\x01"sv},
        {"1.5.0",0x1A36150,0x1A80330,0x1AA3290,0x2D49F00,0x2D4B300,0x2D4CB80,0x1C1D6DE,
         "\x48\x8b\x4d\x08\xe8\x27\x5a\x05\x00\x90\x49\x8b\xce\xe8\x9e\x3d\x31\x01\x90"sv,
         "\x48\x83\xec\x28\x45\x33\xc0\x33\xd2\xe8\x42\xbe\x2c\x01"sv},
    };
    for (const auto& s : samples) {
        windows = {
            {s.tick,s.tickBytes}, {s.loader,s.loaderBytes},
            {s.script,"\x48\x89\x5c\x24\x08\x48\x89\x74\x24\x10\x57\x48\x83\xec\x20"sv},
            {s.top,"\x48\x8b\x51\x08\x48\xb8\xab\xaa\xaa\xaa\xaa\xaa\xaa\x2a"sv},
            {s.entity,"\x48\x83\xec\x28\x45\x8b\xd8\x4c\x8b\xd1\x85\xd2\x7e\x24\x48\x63\xc2\x4c"sv},
            {s.call,"\x48\x89\x5c\x24\x08\x48\x89\x74\x24\x10\x57\x48\x83\xec\x40\x45"sv},
            {s.branch,"\x48\x8b\x8c\x24\x00\x01\x00\x00\x42\x0f\xb6\x4c\x39\x1b\x43\x80\x7c\x6b\x01\x00"
                      "\x0f\x85\x6d\x01\x00\x00\x84\xc9\x48\x8b\x8c\x24\xe0\x02\x00\x00\x0f\x84\x6d\x01\x00\x00"sv}
        };
        auto runtime = [&] { for(auto [rva,code] : windows) std::memcpy(bytes.data()+rva,code.data(),code.size());
            auto result=runtimeSites(base,(char*)s.version.data());
            for(auto [rva,code] : windows) std::memset(bytes.data()+rva,0,code.size());
            return result; };
        const auto r = runtime();
        require(r.build && r.tick == s.tick+4 && r.controller == s.branch+14,"IDB runtime hook points");
        require(!r.nativeJump,"unknown tagged entity push ABI must disable native jumps");
        if (s.version=="Original") {
            windows.push_back({0x2C4EC50,"\x48\x8b\x41\x08\x48\x89\x10\x44\x89\x40\x08\xc7\x40\x10"
                                               "\x02\x00\x00\x00\x48\x83\x41\x08\x18\xc3"sv});
            require(runtime().nativeJump,"original nl_player entity ABI");
            windows.pop_back();
        }
        windows.pop_back();
        require(runtime().build && !runtime().controller,"missing controller must disable only flight");
        windows.pop_back();
        require(!runtime().build,"unmatched VM must disable game callbacks");
        std::cout << "IDB " << s.version << ": update, Luau and controller OK\n";
    }
}

void browse() {
    Camera c;
    c.view[0] = c.view[4] = c.view[8] = c.projection[0] = c.projection[5] = c.projection[11] = 1;
    Snapshot s;
    s.world = 77;
s.triggers=(Trigger*)malloc(sizeof(Trigger)*4);
    for (unsigned i = 0; i < 4; ++i) {
        auto& t = s.triggers[s.triggerCount++]; t = {};
        t.handle = i+1;
        t.origin = {float(i),0,10};
        t.name = s.names.store((char*)"DCBA"+i,1);
    }
    s.triggers[1].globalID=1234;
    s.triggers[2].loadHint=true;
    s.triggers[3].hideReasons=4;
    TriggerBrowser browser;
    Options options;
    auto view = [&](std::initializer_list<BrowseCommand> cmd = {}) {
        BrowseQueue commands; for(auto action:cmd) commands.items[commands.count++]=action;
return browser.update(s,c,options,1280,720,commands);
    };
    require(view().count==3 && view().items[0].trigger->handle==1,"default focus");
    options.showHidden=true;
    require(view().count==4,"non-script hidden reason missing from include hidden");
    options.showHidden=false;
    const auto back = view({{BrowseCommand::scroll,-1}});
    require(back.position==3 && back.manual && back.items[0].trigger->handle==3,"wheel wraps backward");
    auto forward = view({{BrowseCommand::scroll,2},{BrowseCommand::bookmark}});
    require(forward.position==2 && forward.items[0].saved && forward.savedCount==1,"wheel then bookmark");
    std::reverse(s.triggers,s.triggers+s.triggerCount);
    c.view[9] = -2;
    require(view().items[0].trigger->handle==2,"manual selection tracks entity across refreshes");
    require(view({{BrowseCommand::automatic}}).items[0].trigger->handle==3,"resume automatic selection");
    options.order = 1;
    require(view().items[0].trigger->handle==1,"nearest first");
    options.order = 2;
    require(!strcmp(view().items[0].trigger->name,"B"),"sort names without hidden entities");
    options.order = 3;
    require(view().items[0].trigger->loadHint,"load triggers first");
    options.filter = loadFilter;
    require(view().count==1 && view().items[0].trigger->handle==3,"load-only");
    view({{BrowseCommand::bookmark}});
    options.filter = savedFilter;
    require(view().count==2,"saved-only with and without global ID");
    ++s.world;
    s.triggers[2].handle=99;
    require(view().count==1 && view().items[0].trigger->handle==99,"scope handles to the world");
    require(view({{BrowseCommand::bookmark}}).count==0,"unbookmark last saved item");
    require(view({{BrowseCommand::scroll,1}}).position==0,"empty wheel selection");
}

void player() {
    struct SimulatedPlayer final : PlayerAccess {
        Location here{};
        Vec3 velocity{0,-12,0};
        bool available{true};
        Entity active{};
        Entity gravity() override { return active; }
        bool restoreGravity(Entity anomaly) override { active=anomaly; return active!=0; }
        bool readLocation(Location& out) override { out = here; return available; }
        bool teleport(Vec3 p) override { here.camera.position = p; return available; }
        bool restoreCamera(Location& location) override { here = location; return true; }
        void stopBodies() override { velocity = {}; }
    } game;
    PlayerControls controls;
    controls.reset(1,2);
    auto tick = [&](std::initializer_list<PlayerCommand> cmds, FlightInput input = {}, bool canFly = true) {
        PlayerQueue queue; for(auto cmd:cmds) queue.add(cmd);
return controls.update(game,queue,input,canFly);
    };
    tick({{PlayerCommand::load,3}});
    require(game.velocity.y==-12,"empty slot changed player state");
    Entity shifts[]={UINT64_MAX,0x300000001ull,0x500000001ull,0x800000032ull};
    for (unsigned i = 0; i < 4; ++i) {
        game.here = {Pose{{.5f,.5f,-.5f},.5f,{float(i),7,8}},{0,1,0}};
        game.active=shifts[i];
        tick({{PlayerCommand::save,i}});
    }
    require(controls.occupied()==15,"position slots not marked occupied");
    game.here = {};
    for (unsigned i : {2,0,3,1}) {
        game.velocity = {4,10,3};
        tick({{PlayerCommand::load,i}});
        require(game.active==shifts[i],"slot did not restore full gravity handle/normal gravity");
        const auto& p = game.here.camera;
        require(p.position.x==i && p.position.y==7 && p.q.z==-.5f && p.w==.5f &&
                game.here.look.y==1 && game.velocity.length()==0,"pose, rotation, or stop on load");
    }
    tick({{PlayerCommand::toggleFlight}}, {}, false);
    require(!controls.flying(),"unknown controller must not fly");
    game.here.camera = Pose{{0,.70710678f,0},.70710678f,{0,10,0}};
    tick({{PlayerCommand::toggleFlight}});
    for (int i=0; i<120; ++i) {
        game.here.camera.position.y -= .2f;
        tick({});
    }
    require(controls.flying() && game.here.camera.position.y==10,"gravity drift during hover");
    tick({}, {0,0,1,.05f,false});
    require(std::abs(game.here.camera.position.x-.3f)<.001f,"fly along camera forward");
    tick({}, {0,1,0,.05f,true});
    require(std::abs(game.here.camera.position.y-11.2f)<.001f,"boosted ascent");
    tick({}, {0,1,0,.05f,false,true,false});
    require(fabsf(game.here.camera.position.y-14.2f)<.001f,"left mouse 10x");
    tick({}, {0,1,0,.05f,false,false,true});
    require(fabsf(game.here.camera.position.y-17.2f)<.001f,"right mouse 10x");
    tick({}, {0,1,0,.05f,false,true,true});
    require(fabsf(game.here.camera.position.y-47.2f)<.001f,"both mouse buttons 100x");
    tick({}, {0,1,0,.05f,true,true,true});
    require(fabsf(game.here.camera.position.y-167.2f)<.001f,"combined shift boost");
    tick({}, {0,1,0,.05f,false});
    require(fabsf(game.here.camera.position.y-167.5f)<.001f,"boost stuck after release");
    tick({{PlayerCommand::load,3}});
    tick({});
    require(game.here.camera.position.x==3 && game.here.camera.position.y==7,"load replaces flight anchor");
    FlightInput lift{};
    lift.upAxis = {-1,0,0};
    lift.seconds = .05f;
    lift.up = 1;
    tick({}, lift);
    Vec3 point = game.here.camera.position;
    require(fabsf(point.x-2.7f)<.001f && point.y==7 && point.z==8,"E must lift away from a wall after loading, independent of camera pitch");
    lift.up = -1;
    tick({}, lift);
    require((game.here.camera.position-Vec3{3,7,8}).length()<.001f,"Q must travel back toward the wall");
    lift.upAxis = {0,0,1};
    lift.up = 1;
    lift.rightMouse = true;
    tick({}, lift);
    require((game.here.camera.position-Vec3{3,7,11}).length()<.001f,"boosted E did not follow new wall");
    lift.upAxis = {0,-1,0};
    lift.rightMouse = false;
    tick({}, lift);
    require(fabsf(game.here.camera.position.y-6.7f)<.001f,"ceiling E did not invert vertical movement");
    tick({{PlayerCommand::toggleFlight}});
    game.here.camera.position.y -= .2f;
    tick({});
    require(!controls.flying() && game.here.camera.position.y<7,"exit releases gravity");
    controls.reset(2,2);
    tick({{PlayerCommand::load,3}});
    require(game.here.camera.position.y<7 && !controls.occupied(),"world change retained old position");
    tick({{PlayerCommand::toggleFlight}});
    controls.reset(2,3);
    require(!controls.flying(),"new player inherited a flight anchor");
}

void speed() {
    Speedometer meter;
    Vec3 floorUp{0,1,0};
    meter.sample(1,2,{0,0,0},floorUp,.05f,true);
    require(meter.sample(1,2,{120,0,0},floorUp,.05f,true).horizontal==2400.f,"high noclip speed treated as teleport");
    meter={};
    require(meter.sample(1,2,{4,2,7},floorUp,.1f).spatial==0,"initial speed spike");
    Speed reading=meter.sample(1,2,{4.3f,3.2f,7.4f},floorUp,.1f);
    require(std::abs(reading.horizontal-5)<.001f && std::abs(reading.spatial-13)<.001f,
            "expected horizontal XZ 5 m/s and spatial XYZ 13 m/s");
    reading=meter.sample(1,2,{4.3f,2.2f,7.4f},floorUp,.1f);
    require(reading.horizontal==0 && std::abs(reading.spatial-10)<.001f,"fall must not increase 2D speed");
    require(meter.sample(1,2,{1000,0,0},floorUp,.016f).spatial==0,"scripted teleport speed spike");
    require(meter.sample(1,2,{1001,0,0},floorUp,0).horizontal==0,"paused sample");
    require(meter.sample(1,3,{1002,0,0},floorUp,.1f).horizontal==0,"replaced player sample");
    require(meter.sample(2,3,{1003,0,0},floorUp,.1f).horizontal==0,"world change sample");
    for (int32_t i=1; i<=6; i++)
        reading=meter.sample(2,3,{1003,0,i*.05f},floorUp,.01f);
    require(std::abs(reading.horizontal-5)<.001f,"speed depended on tick frequency");
    reading=meter.sample(2,3,{1003,.02f,.3f},floorUp,.005f);
    require(reading.horizontal<.001f && std::abs(reading.spatial-4)<.001f,"speed lagged a simulation step");

    meter={};
    Vec3 wallUp{-1,0,0};
    require(!meter.sample(1,2,{0,0,0},wallUp,.1f).spatial,"sideways save caused speed spike");
    reading=meter.sample(1,2,{0,1,0},wallUp,.1f);
    require(reading.horizontal==10 && reading.spatial==10,"world Y travel along wall lost");
    reading=meter.sample(1,2,{-1,1,0},wallUp,.1f);
    require(reading.horizontal==0 && reading.spatial==10,"wall normal counted in 2D");
    reading=meter.sample(1,2,{.2f,1.3f,.4f},wallUp,.1f);
    require(fabsf(reading.horizontal-5)<.001f && fabsf(reading.spatial-13)<.001f,"sideways mixed motion");
    reading=meter.sample(1,2,{.2f,1.3f,1.4f},{0,0,1},.1f);
    require(reading.horizontal==0 && fabsf(reading.spatial-10)<.001f,"new wall orientation ignored");
    reading=meter.sample(1,2,{.8f,2.1f,1.9f},{.6f,.8f,0},.1f);
    require(fabsf(reading.horizontal-5)<.001f && fabsf(reading.spatial-sqrtf(125))<.001f,"oblique wall projection");
    reading=meter.sample(1,2,{.8f,3.1f,1.9f},floorUp,.1f);
    require(reading.horizontal==0 && fabsf(reading.spatial-10)<.001f,"stale shift on returning to ground");
}

void projection() {
    Camera c;
    c.view[0] = c.view[4] = c.view[8] = 1;
    c.view[9] = -10;
    c.projection[0] = 1;
    c.projection[5] = 2;
    c.projection[11] = 1;
    const auto p = c.project({11,1,4});
    require(p.x/p.w == 0.25f && p.y/p.w == 0.5f, "translated projection");
    require(!c.project({10,0,-1}).visible(), "behind camera");
    auto a = c.project({9,0,-1}), b = c.project({10,0,1});
    require(clipEdge(a,b) && a.w > 0 && std::abs(a.x/a.w + 1) < 0.0001f, "crosses camera and left plane");
    a = {-2,0,1}; b = {2,0,1};
    require(clipEdge(a,b) && a.x == -1 && b.x == 1, "both endpoints outside but segment visible");
    a = {-2,2,1}; b = {2,2,1};
    require(!clipEdge(a,b), "entire segment above viewport");

    Snapshot snapshot;
    snapshot.triggers = (Trigger*)malloc(sizeof(Trigger));
    snapshot.triggerCount = 1;
    Trigger& trigger = snapshot.triggers[0];
    trigger = {};
    trigger.handle = 1;
    trigger.hasBox = true;
    trigger.box = {{10, 1.1f, 1}, {{2, 0, 0}, {0, 0.7f, 0}, {0, 0, 0.25f}}};

    TriggerBrowser browser;
    BrowseQueue commands;
    Options options;
    require(browser.update(snapshot, c, options, 1280, 720, commands).count == 1,
        "visible edge with both the center and every corner offscreen");

    trigger.box.center.z = -1;
    require(!browser.update(snapshot, c, options, 1280, 720, commands).count, "box behind eye");
    trigger.inside = true;
    require(browser.update(snapshot, c, options, 1280, 720, commands).count == 1, "offscreen player overlap");
}

// Byte-addressed test world, independent of the C++ layout of the reader's
// private types. Includes a tag-only component, a live listener, a recycled
// script slot, a released handler, and an avatar in the physics overlap list.
struct Image {
    std::vector<char> bytes = std::vector<char>(0x90000);
    Address ptr(Address offset) { return (Address)bytes.data()+offset; }
    template<class T> void put(Address addr, T value) {
        std::memcpy(&bytes.at(addr), &value, sizeof(value));
    }
    void text(Address view, Address data, std::string_view s) {
        put(view, ptr(data));
        put(view + 8, s.size());
        std::memcpy(&bytes.at(data), s.data(), s.size());
    }
};

void snapshot() {
    Image img;
    constexpr Address world = 0x10000, base = 0x70000, ownerBase = 0x71000;
    constexpr Entity trigger = 0x300000001, owner = 0x600000002, avatar = 0x200000003;
    Layout layout{"test", img.ptr(0x1000), 0, 0, 0};
    img.put(0x1000, img.ptr(0x2000ull));
    img.put(0x2008, img.ptr(world));
    img.put(world+0x58478, img.ptr(0x3000ull));
    img.put(0x3008, 3u);
    img.put(world+0x58510, 4ull);
    img.put(world+0x58530, img.ptr(0x4000ull));
    img.put(0x4010, 1ull); // slot 2: group 1, row 0
    for (unsigned i = 0; i < 3; ++i) {
        img.put(world+0x50+8*i, img.ptr(base + 0x1000*i));
        img.put(world+0x10448+4*i, 1u);
    }
    Address desc = world + 0x18448;
    img.put(desc+8, img.ptr(0x5000ull));
    img.put(desc+16, img.ptr(0x5100ull));
    img.put(desc+28, 6u);
    img.put(0x5000, std::array<unsigned,6>{0x6D14AE32,0x6CFBB2A9,0xA5581AB7,0xBB558037,0xED87AC3B,0x58372DC9});
    img.put(0x5100, std::array<unsigned,6>{0x80,0x100,0x200,0x300,0x500,0x600});
    img.put(base+16, trigger);
    img.put(base+0x100, Pose{{0,0.70710678f,0},0.70710678f,{10,0,6}});
    img.put(base+0x200, img.ptr(0x80000ull));
    img.put(0x80130, Bounds{{0,-1,-1},{4,1,1}});
    img.put(base+0x300, img.ptr(0x81000ull));
    img.put(base+0x308, 1u);
    img.put(base+0x30C, 4u);
    img.put(0x81000, avatar);
    img.put(base+0x500, 2u);
    img.put(base+0x600, 0xABBACAFEull);

    desc += 32;
    img.put(desc+8, img.ptr(0x5200ull));
    img.put(desc+16, img.ptr(0x5300ull));
    img.put(desc+28, 2u);
    img.put(0x5200, std::array<unsigned,2>{0xBA0A2498,0x0BCA075D});
    img.put(0x5300, std::array<unsigned,2>{0x80,0x100});
    img.put(ownerBase+16, owner);
    img.put(ownerBase+0x80, img.ptr(0x82000ull));
    img.put(0x82058, img.ptr(0x83000ull));
    img.text(0x83028, 0x84000, "scripts/damaging_surface.binlua");
    img.text(ownerBase+0x100, 0x84100, "World/Gallery/Controller");

    desc += 32;
    img.put(desc, img.ptr(0x5400ull));
    img.put(desc+24, 1u);
    img.put(0x5400, 0x750A6230u);
    img.put(0x72010, avatar);
    img.put(0x4018, 2ull);
    img.put(desc+8, img.ptr(0x5420ull));
    img.put(desc+16, img.ptr(0x5430ull));
    img.put(desc+28, 1u);
    img.put(0x5420, 0x9B382C56u);
    img.put(0x5430, 0x200u);
    require(component(img.ptr(world),avatar,controllerKey,32)==img.ptr(0x72200) &&
        !component(img.ptr(world),avatar-(1ull<<32),controllerKey,32),"player controller identity and generation");

    img.put(world+0x585B0, img.ptr(0x5500ull));
    img.put(world+0x585B8, 1u);
    img.put(world+0x585C0, img.ptr(0x5600ull));
    img.put(0x5500, 0xAE0B93BAu);
    img.put(0x5600, img.ptr(0x5700ull));
    img.put(0x5700, img.ptr(0x5800ull));
    img.put(0x5860, img.ptr(0x6000ull));
    img.put(0x5868, 4u);
    img.put(0x586C, 8u);
    img.put(0x5870, img.ptr(0x5900ull));
    img.put(0x5878, 1u);
    img.put(0x5900, 3u);
    for (unsigned i = 0; i < 4; ++i) {
        const auto record = 0x6000 + i*32;
        img.put(record, i == 0 ? 0x30DAB912u : 0x11D0DAE4u);
        img.put(record+4, i == 2 ? 0 : 7);
        img.put(record+16, trigger);
        img.put(record+24, i == 1 ? owner - (1ull << 32) : owner);
    }
    Snapshot data;
    capture(data,layout);
    Snapshot current;
    auto sample = [&]() -> Snapshot& {capture(current,layout); return current;};
    require(data.eventsAvailable && data.triggerCount == 1, "group and handler discovery");
    auto& t = data.triggers[0];
    require(t.inside && t.hideReasons==hiddenByScript && t.globalID == 0xABBACAFE, "avatar, script hide bit and GlobalID");
    require(t.hasBox && (t.box.center - Vec3{10,0,4}).length() < 0.001f, "off-center rotated bounds");
    require(std::abs(t.box.distance({10,0,1}) - 1.f) < 0.001f, "distance to rotated face");
    require(t.linkCount == 1 && t.hasMovementEvent() && std::string_view(eventLabel(t.links[0].event).text) == "Enter",
            "only live event links");
    require(std::string_view(shortName(t.links[0].script))=="damaging_surface" && t.hazard == Hazard::toxicSurface &&
            std::string_view(shortName(t.links[0].ownerName))=="Controller", "script and owner resolution");

    // A controller listens to two events on one idle encounter and one
    // trigger_enter. Its trigger's rotated box center differs from its origin.
    WorldData* testWorld = (WorldData*)img.ptr(world);
    Key encounterKeys[] = {encounterKey};
    uint32_t encounterOffsets[] = {0x100};
    Entity fight = 0x700000004;
    testWorld->registry->groupCount = 4;
    testWorld->bases[3] = img.ptr(0x73000);
    testWorld->rows[3] = 1;
    testWorld->descriptors[3] = {nullptr, encounterKeys, encounterOffsets, 0, 1};
    img.put(0x73010, fight);
    Handler* handlers = (Handler*)img.ptr(0x6000);
    Handler saved[] = {handlers[1], handlers[2]};
    handlers[1] = {1, 7, 0, 0, fight, owner};
    handlers[2] = {2, 7, 0, 0, fight, owner};
    img.text(0x83028, 0x84000, "scripts/start_encounter_from_trigger.binlua");
    CaptureFlags markers{false, false, true, false};
    capture(current, layout, markers);
    Survey& sites = current.survey;
    require(!current.triggerCount && sites.encounterCount == 1 && !sites.encounters[0].hasPosition &&
        sites.encounters[0].startCount == 1 && sites.startCount == 1, "entry links with F6 and counters off");
    require(sites.starts[0].trigger == trigger && sites.starts[0].hidden &&
        (sites.starts[0].position - Vec3{10,0,4}).length() < 0.001f, "wrong encounter activation volume");
    handlers[0].owner = owner - (1ull << 32);
    capture(current, layout, markers);
    require(!sites.startCount, "entry from a recycled controller");
    handlers[0].owner = owner;
    img.text(0x83028, 0x84000, "scripts/damaging_surface.binlua");
    capture(current, layout, markers);
    require(!sites.startCount, "unrelated controller classified as an encounter start");
    handlers[1] = saved[0];
    handlers[2] = saved[1];
    testWorld->registry->groupCount = 3;

    Camera camera;
    CaptureFlags flags{true, false, false, false, &camera, 1.5f, false};
    capture(current, layout, flags);
    require(!current.triggerCount, "hidden volume in cropped snapshot");

    flags.showHidden = true;
    capture(current, layout, flags);
    require(current.triggerCount == 1 && current.triggers[0].inside, "inside exemption from distance culling");

    TriggerObjects* overlaps = (TriggerObjects*)component(img.ptr(world), trigger, objectKey, sizeof(TriggerObjects));
    overlaps->current.count = 0;
    capture(current, layout, flags);
    require(!current.triggerCount, "far volume after leaving overlap");

    camera.pose[9] = 10;
    camera.pose[11] = 1;
    capture(current, layout, flags);
    require(current.triggerCount == 1 && current.triggers[0].linkCount == 1,
        "near rotated face lost because the center was out of range");

    Camera moved = camera;
    moved.view[0] = moved.view[4] = moved.view[8] = 1;
    moved.view[9] = -10;
    moved.view[11] = 40;
    moved.pose[11] = -40;
    moved.projection[0] = moved.projection[5] = moved.projection[11] = 1;
    TriggerBrowser browser;
    BrowseQueue commands;
    Options options;
    options.showHidden = true;
    require(!browser.update(current, moved, options, 1280, 720, commands).count,
        "Present used the old camera distance after moving out of range");
    overlaps->current.count = 1;

    // Exercise pages of snapshot-owned text, a recycled source slot sharing
    // the same bucket, and a table that only accepts individual row reads.
    img.put(0x5868,1024u);
    img.put(0x586C,1024u);
    for (unsigned i=4; i<1024; ++i) {
        const auto record=0x6000+i*32;
        img.put(record,0x11D0DAE4u);
        img.put(record+4,7);
        Entity source=trigger;
        if (i%2) source+=1ull<<32;
        img.put(record+16,source);
        img.put(record+24,owner);
    }
    
    Snapshot large; capture(large,layout);
    require(large.triggerCount==1 && large.triggers[0].linkCount==511,"lost or mixed listener generations");
    
    img.put(0x5868,4u);
    img.put(0x586C,8u);
    img.text(0x83028, 0x84000, "scripts/entity_killer.lua");
    require(sample().triggers[0].hazard == Hazard::entityKill, "kill handler on enter");
    for(auto& link:std::span(large.triggers[0].links,large.triggers[0].linkCount))
        require(std::string_view(shortName(link.script))=="damaging_surface" && std::string_view(shortName(link.ownerName))=="Controller","snapshot string lifetime");
    img.text(ownerBase+0x100, 0x84100, "World/Gallery/trigger_load_arena_2");
    require(sample().triggers[0].loadHint,"loading script owner");
    img.text(ownerBase+0x100, 0x84100, "World/Gallery/reload_weapon");
    require(!sample().triggers[0].loadHint,"reload is not level loading");
    img.text(0x83028, 0x84000, "scripts/app_reach_controller.binlua");
    SnapshotBuffers buffers;
    Snapshot& streaming = *buffers.writable();
    capture(streaming, layout);
    require(streaming.loadQueries.count==1 && !streaming.triggers[0].loadHint,"premature load classification");
    auto& query=streaming.loadQueries.items[0];
    query.trigger=trigger;
    query.owner=avatar;
    streaming.matchLoads(streaming.loadQueries);
    require(!streaming.triggers[0].loadHint,"wrong controller matched load trigger");
    query.owner=owner;
    streaming.matchLoads(streaming.loadQueries);
    require(std::string_view(streaming.triggers[0].title().text)=="trigger_add_extra_streaming_pos" &&
            streaming.triggers[0].loadHint,"controller's exported trigger was not recognized");

    // Streaming replaces a group while Present still uses its old trigger and listener.
    buffers.latest = &streaming;
    Snapshot* drawing = buffers.read(img.ptr(world));
    require(drawing && drawing->triggerCount == 1, "no completed trigger snapshot");
    WorldData& live = *(WorldData*)img.ptr(world);
    uint8_t relocated[ownerBase - base];
    memcpy(relocated, (void*)live.bases[0], sizeof(relocated));
    memset((void*)live.bases[0], 0, sizeof(relocated));
    live.bases[0] = (Address)relocated;
    CollisionTemplate* collision =
        (CollisionTemplate*)component(img.ptr(world), trigger, shapeKey, sizeof(CollisionTemplate));
    require(collision && collision->shape, "relocated group lost bounds");
    collision->shape = nullptr;
    img.text(0x83028, 0x84000, "scripts/entity_killer.lua");
    img.put(0x6000, 0x11D0DAE4u);

    for (uint32_t i = 0; i < 4; i++)
    {
        Snapshot* next = buffers.writable();
        capture(*next, layout);
        buffers.latest = next;
    }

    Trigger& original = drawing->triggers[0];
    require(original.hasBox && original.loadHint && !strcmp(shortName(original.links[0].script), "app_reach_controller"),
        "engine update overwrote bounds or script text still in use by Present");
    Snapshot* updated = buffers.read(img.ptr(world));
    require(updated && updated->triggerCount == 1 && !updated->triggers[0].hasBox &&
        updated->triggers[0].hazard == Hazard::nameHint, "relocated exit trigger inherited old bounds or kill handler");
    require(!buffers.read(img.ptr(ownerBase)), "displayed a snapshot from a previous world");

    img.put(world+0x585B8, UINT32_MAX);
    Snapshot partial; capture(partial,layout);
    require(!partial.eventsAvailable && partial.triggerCount == 1 && !partial.triggers[0].hasBox,
            "missing data keeps a position marker without inventing a box");
    img.put(0x2008, UINT64_C(0));
    require(sample().triggerCount==0, "unloaded world");
}

void survey() {
    Image img;
    constexpr Address world=0x10000, base=0x70000, desc=world+0x18448;
    constexpr Entity first=0x400000001, second=0x200000002;
    Layout layout{"test",img.ptr(0x1000),0,0,0};
    img.put(0x1000,img.ptr(0x2000ull));
    img.put(0x2008,img.ptr(world));
    img.put(world+0x58478,img.ptr(0x3000ull));
    img.put(0x3008,1u);
    img.put(world+0x58510,3ull);
    img.put(world+0x58530,img.ptr(0x4000ull));
    img.put(0x4010,1ull<<32); // group 0, second row
    img.put(world+0x50,img.ptr(base));
    img.put(world+0x10448,2u);
    img.put(desc+8,img.ptr(0x5000ull));
    img.put(desc+16,img.ptr(0x5100ull));
    img.put(desc+28,4u);
    img.put(0x5000,std::array<unsigned,4>{0x79B14CE7,0x6CFBB2A9,0x7087A9B2,0x0BCA075D});
    img.put(0x5100,std::array<unsigned,4>{0x100,0x300,0x400,0x800});
    img.put(base+16,first);
    img.put(base+24,second);
    img.put(base+0x108,std::uint8_t(1));
    img.put(base+0x10C,0x10000010u);
    img.put(base+0x110,7u);
    std::memcpy(&img.bytes[base+0x114],"jp_home",7);
    constexpr auto dev=base+0x100+40;
    constexpr std::string_view name="wsg_jp_debug_dq_s1p1_wake_up_020_dylan_cell";
    img.put(dev+12,0x10000040u);
    img.put(dev+16,unsigned(name.size()));
    img.put(dev+20,img.ptr(0x80000ull));
    std::memcpy(&img.bytes[0x80000],name.data(),name.size());
    img.put(dev+36,std::uint8_t(1));
    img.put(base+0x300,Pose{{},1,{1,2,3}});
    img.put(base+0x320,Pose{{},1,{4,5,6}});
    img.text(base+0x810,0x81000,"world/UpperFloor/Cell");
    constexpr auto fight=base+0x400+384;
    img.put(fight+8,5u);
    img.put(fight+88,2u);
    img.put(fight+32,img.ptr(0x82000ull));
    img.put(fight+40,2u);
    img.put(fight+44,2u);
    img.put(fight+48,img.ptr(0x82100ull));
    img.put(fight+56,1u);
    img.put(fight+60,1u);
    img.put(0x8200C,5u);
    img.put(0x8201C,2u);
    img.put(0x8210C,1u);
    Snapshot current;
    Survey& data = current.survey;
    CaptureFlags flags{false, true, true, true};
    capture(current, layout, flags);
    require(!current.hasTriggers && !current.triggerCount && data.jumpCount == 2 && data.encounterCount == 2,
        "survey with F6 off");
    auto& point=data.jumps[0];
    require(point.name==name && point.development && point.hasPosition && point.position.y==5 && point.matches("UPPER",1) &&
            point.matches("Dylan",2) && !point.matches("",3),"development point or path search");
    require(data.jumps[1].startup && std::string_view(data.jumps[1].name)=="jp_home" && !data.jumps[1].matches("",1),
            "inline jump string and startup flag");
    require(liveJump(img.ptr(world),second) && !liveJump(img.ptr(world),second-(1ull<<32)),"stale destination");
    require(data.encounters[0].hasPosition && data.encounters[0].position.z == 6 &&
        !strcmp(data.encounters[0].name, "Cell") && !strcmp(data.encounters[0].path, "world/UpperFloor/Cell"),
        "encounter location lost when sorting by remaining enemies");
    require(data.encounters[1].hasPosition && data.encounters[1].position.x == 1 && !data.encounters[1].wave,
        "idle encounter missing before the first wave");
    require(data.encounters[0].remaining==8 &&
            data.encounters[0].wave==3 && data.encounters[0].waves==5,"wave counters");
    img.put(fight+40,UINT32_MAX);
    img.put(dev+16,UINT32_MAX);
    capture(current, layout, flags);
    require(!liveJump(img.ptr(world),second) && data.encounterCount == 2 && !data.encounters[0].wave &&
        !data.encounters[1].wave, "invalid counters leaked into the location survey");
    img.put(base+0x320, Pose{{},0,{4,5,6}});
    capture(current, layout, {false, false, true, false});
    require(!data.encounters[1].hasPosition && !data.encounters[1].remaining, "invalid encounter transform");
    img.put(0x2008,0ull);
    capture(current, layout, flags);
    require(!data.jumpCount && !data.encounterCount && !data.startCount,"stale world survey");
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc == 2) {
            HANDLE file = CreateFileW(argv[1], GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            require(file != INVALID_HANDLE_VALUE, "cannot open executable");
            HANDLE mapping = CreateFileMapping(file, nullptr, PAGE_READONLY | SEC_IMAGE_NO_EXECUTE,
                                                0, 0, nullptr);
            CloseHandle(file);
            require(mapping, "cannot map executable");
            const auto view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
            CloseHandle(mapping);
            require(view, "cannot read executable");
            const auto base = reinterpret_cast<Address>(view);
            const auto pe = (const IMAGE_NT_HEADERS64*)(base + ((const IMAGE_DOS_HEADER*)view)->e_lfanew);
            const auto layout = identify(base,pe->OptionalHeader.SizeOfImage);
            require(layout.build, "unsupported image");
            const auto runtime = runtimeSites(base,layout.build);
            const auto splash = splashSite(base,layout.build);
            require(materialMode(base,layout.build), "unrecognized material view");
            UnmapViewOfFile(view);
            require(splash.check, "unrecognized startup splash check");
            require(runtime.build && runtime.controller && runtime.nativeJump, "unrecognized VM, jump or noclip site");
            std::cout << layout.build << ": world slot 0x" << std::hex << layout.worldSlot - base
                      << ", perspective 0x" << layout.perspective - base << ", orthographic 0x"
                      << layout.orthographic - base << ", selector 0x" << layout.useOrtho - base
                      << ", startup splash flag 0x" << splash.current - base << '\n';
        }
        require(offsetof(WorldData,bases)==0x50 && offsetof(WorldData,rows)==0x10448 && offsetof(WorldData,descriptors)==0x18448 &&
                offsetof(WorldData,registry)==0x58478 && offsetof(WorldData,versions)==0x584E8 &&
                offsetof(WorldData,slotCount)==0x58510 && offsetof(WorldData,locations)==0x58530 &&
                offsetof(WorldData,environmentValues)==0x585C0, "world ABI");
        require(sizeof(ScriptComponent)==24 && sizeof(JumpComponent)==40 && sizeof(EncounterComponent)==384 &&
                offsetof(Lua,context)==0x78 && offsetof(ScriptContext,slots)==0x20 &&
                offsetof(ScriptContext,mask)==0x30 && sizeof(ScriptSlot)==12, "component and VM ABI");
        signatures();
        runtimeSignatures();
        browse();
        player();
        speed();
        projection();
        snapshot();
        survey();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}