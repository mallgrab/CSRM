#include <algorithm>
#include <array>
#include <memory>
#include <span>
#include <string_view>
#include <wrl/client.h>
#include <vector>
#include "renderer.h"
#include "panels.h"
#include "resonant_imgui.h"

#include <dxgi1_4.h>
#include <format>
#include <fstream>
#include <future>
#include <iostream>
#include <stdexcept>

namespace {

using Microsoft::WRL::ComPtr;

void check(HRESULT hr) {
    if (FAILED(hr)) throw std::runtime_error(std::format("D3D12 smoke test failed: 0x{:08X}", unsigned(hr)));
}

void scene(Snapshot& s) {
    s.triggers=(Trigger*)malloc(3*sizeof(Trigger));
    s.eventsAvailable = true;
    auto add = [&](char* name, Vec3 origin, Vec3 half, float yaw) -> Trigger& {
        auto& t = s.triggers[s.triggerCount++]; t = {};
        t.handle = s.triggerCount;
        t.globalID = 0x10000000 + t.handle;
        t.name = name;
        t.origin = origin;
        Pose pose{{0, std::sin(yaw/2), 0}, std::cos(yaw/2), origin};
        t.hasBox=true; Bounds bounds{half * -1, half}; t.box = Box::from(pose, bounds);
        return t;
    };
    auto& gate = add("Gallery doorway", {-1.35f,1.7f,8}, {1.35f,1.7f,0.65f}, -0.3f);
    static Link links[] = {{0x30DAB912,42,"gallery_sequence.luau","Controller"},
                  {0x11D0DAE4,42,"gallery_sequence.luau","Controller"}};
    gate.links = links; gate.linkCount=2;
    add("Damage floor", {-2.7f,0.2f,5.6f}, {1.15f,0.2f,1.1f}, 0.3f).hazard = Hazard::nameHint;
    add("Side corridor", {-7.6f,1.4f,11}, {1.8f,1.4f,1.6f}, 0.6f);

}

// One box per 40-pixel tile. Force buffer growth, an orthographic camera
// and a wire-only frame with no ImGui vertices.
void grid(Snapshot& snapshot, Camera& camera)
{
    camera = {};
    camera.view[0] = camera.view[4] = camera.view[8] = 1;
    camera.view[9] = -4;
    camera.pose[9] = 4;
    camera.projection[0] = 1.0 / 16;
    camera.projection[5] = 1.0 / 9;
    camera.projection[15] = 1;

    snapshot.triggerCount = 32 * 18;
    snapshot.triggers = (Trigger*)realloc(snapshot.triggers, snapshot.triggerCount * sizeof(Trigger));

    for (uint32_t i = 0; i < snapshot.triggerCount; i++)
    {
        Trigger& trigger = snapshot.triggers[i];
        trigger = {};
        trigger.handle = i + 1;
        trigger.hasBox = true;
        trigger.box = {{i % 32 - 11.5f, 8.5f - i / 32, 1}, {{0.25f, 0, 0}, {0, 0.25f, 0}, {0, 0, 0.25f}}};
    }
}

// Exercise the real F10 controls in a second context. The producer's
// frame is already gone when the presenter receives its geometry.
PanelFrame* tools(ToolPage page, Survey& survey, PlayerStats& player, Options settings,
                 TriggerSummary summary, bool focused) {
    auto* context = ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    setupFonts(io);
    setupToolStyle();
    ImGuiStyle& style=ImGui::GetStyle();
    if(fabsf(style.Colors[ImGuiCol_FrameBg].x*255-18)>.01f ||
       fabsf(style.Colors[ImGuiCol_Button].y*255-55)>.01f ||
       fabsf(style.Colors[ImGuiCol_WindowBg].z*255-30)>.01f ||
       fabsf(style.Colors[ImGuiCol_CheckMark].x-55.f/255.f-.22f)>.001f ||
       style.WindowPadding.x!=8 || style.ScrollbarSize!=14)
        throw std::runtime_error("Expected CSRM colors with default ImGui metrics");
    io.Fonts->Build();
    io.DisplaySize = {1280,720};
    ToolMenu menu{page};
    WarpRequest request;
    PlayerQueue commands;
    LONG mode=0;
    MaterialView material{&mode};
    bool open=true;
    for (int i=0; i<3; ++i) {
        ImGui::NewFrame();
        if (i==1 && !focused) ImGui::SetWindowFocus(nullptr);
        if (beginTools(menu,open)) {
            if (page==ToolPage::warp) warpControls(menu,&survey,player,true,request);
            if (page==ToolPage::triggers) triggerControls(settings,summary,nullptr);
            if (page==ToolPage::player) playerControls(settings,player,false,commands,material);
            if (page==ToolPage::combat) combatControls(settings,&survey,player);
            if (page == ToolPage::keys)
                mod.shortcuts.controls();
            if (page==ToolPage::player && i==2 && ImGui::GetScrollMaxY()>0)
                throw std::runtime_error("Player page cannot show all four slots at the default size");
        }
        endTools();
        ImGui::Render();
    }
    if (request.world || commands.count || mode || menu.page!=page) throw std::runtime_error("Opening F10 caused a player action or changed tabs");
    static PanelBuffers buffers;
    auto result=buffers.writable();
    result->capture(*ImGui::GetDrawData(),menu.page);
    buffers.reading=buffers.latest=result;
    // Publish more ticks than there are spare frames while a Present
    // still needs all vertices, commands, page and dimensions of this one.
    ImDrawData blank;
    for (int i=0;i<20;++i) {
        auto next=buffers.writable();
        next->capture(blank,menu.page);
        buffers.latest=next;
    }
    ImGui::DestroyContext(context);
    return result;
}

// Use a WARP texture as a stand-in for the swap-chain resource. No HWND or
// game process is used. Inspect the GPU result rather than just draw counts.
void render(bool save) {
    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter> warp;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    check(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)));
    check(D3D12CreateDevice(warp.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)));
    D3D12_COMMAND_QUEUE_DESC q{};
    check(device->CreateCommandQueue(&q, IID_PPV_ARGS(&queue)));
    constexpr unsigned width = 1280, height = 720;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = desc.DepthOrArraySize = 1;
    desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    ComPtr<ID3D12Resource> target;
    check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
        D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, IID_PPV_ARGS(&target)));
    ComPtr<ID3D12DescriptorHeap> rtvs;
    D3D12_DESCRIPTOR_HEAP_DESC rtv{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1};
    check(device->CreateDescriptorHeap(&rtv, IID_PPV_ARGS(&rtvs)));
    const auto handle = rtvs->GetCPUDescriptorHandleForHeapStart();
    device->CreateRenderTargetView(target.Get(), nullptr, handle);

    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> cmd;
    ComPtr<ID3D12Fence> fence;
    check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
    check(device->CreateCommandAllocator(q.Type, IID_PPV_ARGS(&allocator)));
    check(device->CreateCommandList(0, q.Type, allocator.Get(), nullptr, IID_PPV_ARGS(&cmd)));
    auto execute = [&](unsigned serial) {
        check(cmd->Close());
        ID3D12CommandList* batch[]{cmd.Get()};
        queue->ExecuteCommandLists(1, batch);
        check(queue->Signal(fence.Get(), serial));
        check(fence->SetEventOnCompletion(serial, nullptr));
    };
    const float background[]{0.06f,0.12f,0.18f,1};
    cmd->ClearRenderTargetView(handle, background, 0, nullptr);
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Transition = {target.Get(), 0, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT};
    cmd->ResourceBarrier(1, &barrier);
    execute(1);

    Camera camera;
    camera.view[0] = camera.view[4] = camera.view[8] = 1;
    camera.pose[0] = camera.pose[4] = camera.pose[8] = 1;
    camera.view[10] = -1.65;
    camera.pose[10] = 1.65;
    camera.projection[0] = 1;
    camera.projection[5] = double(width) / height;
    camera.projection[11] = 1;
    Renderer renderer;
    auto survey = std::make_shared<Survey>();
    survey->world=1;
    survey->jumps=(JumpPoint*)malloc(9*sizeof(JumpPoint));
    survey->spawns=(SpawnPoint*)malloc(sizeof(SpawnPoint));
    survey->encounters=(Encounter*)malloc(sizeof(Encounter));
    for (const char* name : {"wsg_jp_debug_dq_s1p1_wake_up_010_start","wsg_jp_debug_dq_s1p1_wake_up_020_dylan_cell",
                              "wsg_jp_debug_dq_s1p1_wake_up_030_executive_hub","jp_debug_ELEVATOR_TEST",
                              "jp_debug_JESSE_RITUAL_1_TEST","jp_dq_s3p4_the_anomaly_start",
                              "jp_con_final_final_conduit_falling_corridor","jp_oldest_house","jp_new_game_start"}) {
        const auto i=size_t(survey->jumpCount);
        survey->jumps[survey->jumpCount++]={i+1,(char*)name,"",Vec3{24.5f,8,-56.3f},i<4,i==8,i<7,i<3,true};
    }
    survey->spawns[survey->spawnCount++]={{-4,0,9},"Hall"};
    survey->enemies = (Enemy*)malloc(sizeof(Enemy));
    survey->enemies[survey->enemyCount++] = {32, 17, 5, {-6, 2, 8}, "Soldier", "soldier_script", 0.75f, 400, 4};
    survey->encounters[survey->encounterCount++]={17,"Gallery",2,4,6};
    PlayerStats player{1,Vec3{0,1.65f,0},true,{6,7.25f},"combat",3};

    ComPtr<ID3D12Resource> output;
    heap.Type = D3D12_HEAP_TYPE_READBACK;
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = width * height * 4;
    desc.Height = 1;
    desc.Format = DXGI_FORMAT_UNKNOWN;
    desc.Flags = D3D12_RESOURCE_FLAG_NONE;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
        D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&output)));
    D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
    src.pResource = target.Get();
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.pResource = output.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint.Footprint = {DXGI_FORMAT_R8G8B8A8_UNORM, width, height, 1, width*4};
    unsigned serial = 1;
    Snapshot snapshot; scene(snapshot);
    TriggerBrowser browser;
    constexpr ToolPage pages[]{ToolPage::triggers,ToolPage::warp,ToolPage::player,ToolPage::combat,
                               ToolPage::warp,ToolPage::triggers,ToolPage::keys,ToolPage::triggers,ToolPage::triggers};
    for (size_t pass = 0; pass < std::size(pages); ++pass) {
        Options settings;
        if (settings.speedometer || settings.enemies)
            check(E_FAIL);

        settings.speedometer = pass == 3;
        settings.enemies = pass == 3;
        if (pass == 0 || pass >= 4) settings.enabled = true;
        if (pass == 6 || pass == 8)
            settings.details = false;

        settings.collision = pass == 2 || pass == 8;
        OverlayFrame frame;
        if (pass == 8)
            grid(snapshot, camera);
        else if (settings.enabled || pass == 3 || pass == 1)
        {
            frame.survey=survey.get();
            frame.player=player;
            if (pass == 1)
                settings.spawns = false;
        }
        BrowseQueue commands; if (settings.enabled) frame.triggers = browser.update(snapshot,camera,settings,width,height,commands);
        PanelFrame* panels=nullptr;
        if (pass < 7)
            panels=std::async(std::launch::async,tools,pages[pass],std::ref(*survey),std::ref(player),
                              settings,frame.triggers.summary(),pass!=5).get();
        auto c = std::make_shared<CollisionFrame>();
        if (settings.collision) {
            c->lines=(CollisionLine*)malloc(2*sizeof(CollisionLine));
            c->lines[c->lineCount++]={{-2,1.65f,-1},{2,1.65f,4},Surface::moving};
            c->lines[c->lineCount++]={{-1,1,6},{1,2,6},Surface::fixed};

            if (pass == 8)
            {
                c->lineCount = 1;
                c->lines[0] = {{-12, 9, 0}, {20, 9, 0}, Surface::moving};
            }

            frame.collision = c.get();
        }
        if (renderer.submit(queue.Get(), target.Get(), frame, camera, settings, panels)!=(panels!=nullptr))
            throw std::runtime_error("Displayed tools panel did not enable input");
        check(allocator->Reset());
        check(cmd->Reset(allocator.Get(), nullptr));
        auto transition = [&](D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
            barrier.Transition.StateBefore = before;
            barrier.Transition.StateAfter = after;
            cmd->ResourceBarrier(1, &barrier);
        };
        transition(D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE);
        cmd->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        transition(D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        cmd->ClearRenderTargetView(handle, background, 0, nullptr);
        transition(D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
        execute(++serial);
        unsigned char* pixels{};
        check(output->Map(0, nullptr, reinterpret_cast<void**>(&pixels)));

        if (pass == 8)
        {
            if (pixels[4 * 500] <= 120)
                check(E_FAIL);

            for (uint32_t i = 0; i < 32 * 18; i++)
            {
                uint32_t x = 20 + 40 * (i % 32);
                uint32_t y = 10 + 40 * (i / 32);
                uint8_t* edge = pixels + 4 * (y * width + x);

                if (edge[2] < 180 || edge[2] <= edge[0] + 60)
                {
                    printf("Missing trigger grid edge at %u,%u\n", x, y);
                    check(E_FAIL);
                }
            }

            output->Unmap(0, nullptr);
            continue;
        }

        unsigned mint{}, red{}, blue{}, backgroundPixels{}, panelText{}, tint{}, readout{}, spawn{};
        uint32_t enemyText{};
        unsigned corner{}, detail{}, centerPixels{}, speedPixels{}, indicator{}, left=width, right=0;
        std::ofstream file;
        if (save) {
            constexpr const char* shots[]{"render.ppm","warp.ppm","player.ppm","combat.ppm","volumes.ppm","unfocused.ppm","details-off.ppm","closed.ppm"};
            file.open(shots[pass], std::ios::binary);
            file << "P6\n" << width << " " << height << "\n255\n";
        }
        for (unsigned i = 0; i < width * height; ++i) {
            auto p = pixels + 4*i;
            if (save) file.write(reinterpret_cast<const char*>(p), 3);
            const bool scenePixel=p[0]==15 && p[1]==31 && p[2]==46;
            const bool bright=p[0]>190 && p[1]>190 && p[2]>190;
            backgroundPixels += scenePixel;
            const auto x=i%width, y=i/width;
            // Only the menu should be monochrome. The scene and debug geometry
            // immediately outside its bounds are deliberately colored.
            if (x>=884 && x<1260 && y>=20 && y<400) {
                panelText += bright;
                tint += std::max({p[0],p[1],p[2]}) - std::min({p[0],p[1],p[2]}) > 8;
                continue;
            }
            if (x<520 && y<190 && !scenePixel) ++corner;
            if (x>170 && x<375 && y>270 && y<335 && bright)
                enemyText++;
            if (x<375 && y>625 && !scenePixel) ++detail;
            if (x>470 && x<590 && y>295 && y<375 && !scenePixel) ++indicator;
            if (x>515 && x<765 && y>346 && y<374 && !scenePixel) ++centerPixels;
            if (x>515 && x<765 && y>height-48 && y<height-10 && !scenePixel) {
                ++speedPixels;
                if (bright) {
                    ++readout;
                    left=std::min(left,x);
                    right=std::max(right,x);
                }
            }
            if (x>344 && x<368 && y>445 && y<479) spawn += p[0]>200 && p[1]<95;
            if (y < 210 || y >= 550) continue;
            mint += p[1] > 170 && p[0] < 100;
            red += p[0] > 155 && p[1] < 130;
            blue += p[2] > 170 && p[2] > p[0]+60;
        }
        output->Unmap(0, nullptr);
        if (panels && (panelText < 700 || tint)) throw std::runtime_error("Missing or tinted F10 panel");
        if (corner) throw std::runtime_error("Unexpected top-left HUD");
        if (settings.enabled && indicator) throw std::runtime_error("Unexpected floating trigger indicator");
        bool expected = pass==0 || pass==4 || pass==5 || pass==7;
        if ((expected && detail<10000) || (!expected && detail))
            throw std::runtime_error("Listener panel did not follow the drawing checkboxes");
        if (backgroundPixels < width * height / 3) throw std::runtime_error("Lost original scene pixels");
        if (settings.enabled && (mint < 100 || red < 100 || blue < 100))
            throw std::runtime_error("Expected three trigger colors");
        if (pass == 1 && (mint || red || blue)) throw std::runtime_error("Triggers visible by default");
        if ((pass == 1 && (enemyText || speedPixels)) || (pass == 3 && enemyText < 80))
            check(E_FAIL);
        if (pass == 2 && red < 50) throw std::runtime_error("Missing collision-only clipped edge");
        if (pass==3 && (spawn<45 || readout<100 || centerPixels || speedPixels>2500 || std::abs(int(left+right)-int(width))>6))
            throw std::runtime_error("Expected spawn marker and bottom-center, unboxed speed readings");
    }
}
} // namespace

int main(int argc, char**) {
    try { render(argc > 1); }
    catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
