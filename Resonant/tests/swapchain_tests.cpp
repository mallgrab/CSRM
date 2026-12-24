#include <algorithm>
#include <array>
#include <memory>
#include <span>
#include <string_view>
#include <wrl/client.h>
#include <vector>
#include "dxgi.h"
#include "menu_input.h"

#include <dxgi1_4.h>
#include <setjmp.h>
#include <format>
#include <iostream>
#include <stdexcept>
#ifdef TD_INPUT_LOG
#include <fstream>
#include <share.h>
#endif

namespace {

using Microsoft::WRL::ComPtr;

void check(HRESULT hr) {
    if (FAILED(hr)) throw std::runtime_error(std::format("DXGI failure 0x{:08X}", unsigned(hr)));
}

// Only the test host creates a window. It stays hidden and supplies the HWND
// that a real application would normally pass to its own DXGI factory.
struct Host {
    HWND window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 640, 480,
                                  nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    ~Host() { if (window) DestroyWindow(window); }
};

#ifdef TD_INPUT_LOG
void traceTest(HWND window) {
    traceWatch(window);
    for (bool block : {false,true}) {
        MSG m{};
        if (!PostMessageW(window,WM_KEYUP,VK_LEFT,0) ||
            !PeekMessageW(&m,window,WM_KEYUP,WM_KEYUP,PM_REMOVE))
            throw std::runtime_error("Could not queue diagnostic input");
        traceIncoming(m.message);
        if (block) {
            traceBlocked(m.message);
            m.message=WM_NULL;
        }
        DispatchMessageW(&m);
    }
    FILE* file=_wfsopen(TD_INPUT_LOG,L"w",_SH_DENYNO);
    if (!file) throw std::runtime_error("Cannot open debug test trace");
    traceSample(file);
    std::ifstream reader(TD_INPUT_LOG);
    std::string text(std::istreambuf_iterator<char>{reader},{});
    std::fclose(file);
    traceWatch(nullptr);
    if (text.find("key=2/1/1")==std::string::npos)
        throw std::runtime_error("Live trace could not distinguish blocked and dispatched keys");
}
#endif

unsigned draws{};
ID3D12CommandQueue* expectedQueue{};
ID3D12Resource* expectedBuffer{};
HWND expectedWindow{};
jmp_buf interrupted;
bool interruptDraw{};

void frame(Renderer& renderer, ID3D12CommandQueue* queue, ID3D12Resource* buffer, HWND window) {
    if (interruptDraw)
    {
        interruptDraw = false;
        longjmp(interrupted, 1);
    }

    if (queue != expectedQueue || buffer != expectedBuffer || window != expectedWindow)
        throw std::runtime_error("Wrong queue, back buffer or window");
    // Exercise renderer initialization, GPU submission and release on resize.
    Camera camera;
    camera.view[0] = camera.view[4] = camera.view[8] = 1;
    camera.projection[0] = camera.projection[5] = camera.projection[11] = 1;
    Trigger trigger;
    trigger.hasBox = true;
    trigger.box = {{0, 0, 4}, {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    Visible visible{&trigger};
    OverlayFrame overlay;
    overlay.triggers.items = &visible;
    overlay.triggers.count = 1;
    Options options;
    options.enabled = true;
    options.details = false;

    if (renderer.submit(queue, buffer, overlay, camera, options) || renderer.failed())
        throw std::runtime_error("HUD-only frame claimed menu input");
    ++draws;
}

// Exercise the real HWND message path. The mouse pointer and ShowCursor
// counter belong to this test thread; no input is sent to another window.
void cursorTest(HWND window, bool deactivate) {
    auto visibility = [] {
        ShowCursor(TRUE);
        return ShowCursor(FALSE);
    };
    const auto original = SetCursor(nullptr);
    ShowCursor(FALSE);
    const int hidden = ShowCursor(FALSE);
    MenuCursor cursor;
    cursor.show(window,LoadCursorW(nullptr,IDC_ARROW));
    const auto beam = LoadCursorW(nullptr,IDC_IBEAM);
    cursor.show(window,beam);
    SetCursor(nullptr);
    SendMessageW(window,WM_SETCURSOR,WPARAM(window),MAKELPARAM(HTCLIENT,WM_MOUSEMOVE));
    const bool native = GetCursor()==beam && visibility()>=0;
    // A queued game command can still run after F10 has shown the pointer.
    ShowCursor(FALSE);
    SetCursor(nullptr);
    cursor.show(window,beam);
    const bool reclaimed = GetCursor()==beam && visibility()>=0;
    if (deactivate) {
        SendMessageW(window,WM_ACTIVATEAPP,FALSE,0);
        if (cursor.window() || GetCursor() || visibility()!=hidden-1)
            throw std::runtime_error("Menu cursor survived deactivation");
        cursor.show(window,beam);
    }
    const auto gameCursor = LoadCursorW(nullptr,IDC_CROSS);
    SetCursor(gameCursor);
    cursor.show(window,beam,false);
    // Close via a motion packet arriving before the close notification.
    cursor.sync(window,false,beam,false);
    const bool released = !cursor.window() && GetCursor()==gameCursor;
    cursor.reset();
    const int restored = ShowCursor(TRUE); // balance the game's extra hide
    ShowCursor(TRUE);
    ShowCursor(TRUE);
    SetCursor(original);
    if (!native || !released || restored!=hidden)
        throw std::runtime_error("Menu cursor did not restore the game's cursor state");
    if (!reclaimed) throw std::runtime_error("Game hide command left the open menu without a cursor");
}

void buttonTest() {
    MouseButtons buttons;
    buttons.consume(false,RI_MOUSE_RIGHT_BUTTON_DOWN);
    if (!buttons.consume(true,0) || !buttons.consume(true,RI_MOUSE_LEFT_BUTTON_DOWN) ||
        buttons.consume(true,RI_MOUSE_RIGHT_BUTTON_UP))
        throw std::runtime_error("F10 swallowed the release of a gameplay drag");
    if (!buttons.consume(false,RI_MOUSE_LEFT_BUTTON_UP) ||
        buttons.consume(false,RI_MOUSE_LEFT_BUTTON_DOWN) || buttons.consume(false,RI_MOUSE_LEFT_BUTTON_UP))
        throw std::runtime_error("Closing F10 leaked a click or stuck a button");
    if (!buttons.consume(true,RI_MOUSE_BUTTON_4_DOWN) || buttons.consume(true,RI_MOUSE_BUTTON_5_UP) ||
        !buttons.consume(false,RI_MOUSE_BUTTON_4_UP))
        throw std::runtime_error("Overlapping mouse releases lost their owner");
}

// Exercise the real HWND/subclass boundary without generating desktop input.
// Only the packet reader is simulated; the MSG passes through DispatchMessage.
void rawDispatchTest(HWND window) {
    static unsigned reads{}, delivered{};
    static DWORD type=RIM_TYPEMOUSE;
    MenuInput input([](HRAWINPUT,UINT,void* data,UINT*,UINT) -> UINT {
        ++reads;
        auto& packet=*static_cast<RAWINPUT*>(data);
        packet.header.dwType=type;
        packet.data.mouse.lLastX=3;
        return sizeof(packet);
    });
    const SUBCLASSPROC game=[](HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR) -> LRESULT {
        if (m==WM_INPUT) ++delivered;
        return DefSubclassProc(h,m,w,l);
    };
    if (!SetWindowSubclass(window,game,0,0)) throw std::runtime_error("Missing test window handler");
    const auto arrow=LoadCursorW(nullptr,IDC_ARROW);
    auto packet=[&] {
        MSG m{window,WM_INPUT,RIM_INPUT,0};
        const auto before=reads;
        if (input.consume(m,mod.toolsVisible) || reads!=before)
            throw std::runtime_error("Raw input was intercepted before Windows dispatch");
        DispatchMessageW(&m);
    };
    for (unsigned i=0;i<100;++i) {
        mod.toolsVisible=true;
        input.cursor.show(window,arrow);
        for (int j=0;j<200;++j) packet();
        if (reads!=(i+1)*201-1 || delivered!=2*i)
            throw std::runtime_error("Open menu did not filter raw motion at the HWND");
        type=RIM_TYPEKEYBOARD;
        packet();
        type=RIM_TYPEMOUSE;
        mod.toolsVisible=false;
        packet(); // before the close wakeup has restored the cursor
        input.sync(window,false,arrow,false);
        if (delivered!=2*(i+1))
            throw std::runtime_error("Keyboard or first post-close motion failed to reach the game");
    }
    input.watchRaw(nullptr);
    RemoveWindowSubclass(window,game,0);
}

void shortcutTest(HWND window)
{
    ModState state;
    Shortcuts& keys = state.shortcuts;
    char folder[MAX_PATH], file[MAX_PATH];
    if (!GetTempPathA(MAX_PATH, folder) || !GetTempFileNameA(folder, "key", 0, file))
        check(E_FAIL);

    keys.load(file);
    MSG bind{window, WM_KEYDOWN, 'K'};
    MSG repeat{window, WM_KEYDOWN, 'K', 1u << 30};
    MSG release{window, WM_KEYUP, 'K'};
    MSG original{window, WM_KEYDOWN, VK_F6};
    MSG menu{window, WM_SYSKEYDOWN, VK_F10};
    MSG wheel{window, WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, WHEEL_DELTA)};
    MSG save{window, WM_KEYDOWN, '1'};
    int32_t mods = Shortcuts::ctrl | Shortcuts::shift;

    keys.editing = Shortcuts::triggers;
    if (!keys.handle(state, bind, mods) || !keys.handle(state, repeat, mods) ||
        !keys.handle(state, release, 0) || state.options.enabled || keys.handle(state, original, 0) ||
        keys.handle(state, bind, 0) || !keys.handle(state, bind, mods) || !state.options.enabled)
        check(E_FAIL);

    keys.editing = Shortcuts::hidden;
    if (!keys.handle(state, bind, mods) || !keys.warning.text[0] || keys.keys[Shortcuts::hidden] != VK_F5)
        check(E_FAIL);

    keys.disabled = true;
    keys.save();
    Shortcuts loaded;
    loaded.load(file);
    DeleteFileA(file);
    if (!loaded.disabled || loaded.keys[Shortcuts::triggers] != (mods | 'K') ||
        keys.handle(state, bind, mods) || keys.handle(state, wheel, Shortcuts::ctrl) ||
        keys.handle(state, save, Shortcuts::ctrl) || state.player.count || state.browse.count ||
        !state.options.enabled || !keys.handle(state, menu, 0) || !state.toolsOpen())
        check(E_FAIL);

    keys.disabled = false;
    keys.reset();
    if (!keys.handle(state, wheel, Shortcuts::ctrl) || state.browse.count != 1 ||
        !keys.handle(state, original, 0) || state.options.enabled)
        check(E_FAIL);
}

void rapidCloseTest(HWND window) {
    ModState state;
    MenuInput input;
    const auto arrow=LoadCursorW(nullptr,IDC_ARROW);
    auto toggle = [&](bool system) {
        const UINT down=system ? WM_SYSKEYDOWN : WM_KEYDOWN;
        const UINT up=system ? WM_SYSKEYUP : WM_KEYUP;
        MSG start{window,down,VK_F10,1}, repeat{window,down,VK_F10,1u<<30}, end{window,up,VK_F10,0};
        if (!state.shortcuts.handle(state,start,0) ||
            !state.shortcuts.handle(state,repeat,0) ||
            !state.shortcuts.handle(state,end,0))
            throw std::runtime_error("F10 reached the game's system menu");
    };
    auto consumed = [&](UINT msg, WPARAM w=0, LPARAM l=0) {
        MSG m{window,msg,w,l}; return input.consume(m,state.toolsVisible && input.cursor.window()==window);
    };
    auto gameplay = [&] {
        if (state.toolsVisible || consumed(WM_MOUSEMOVE) || consumed(WM_KEYDOWN,'W') ||
            consumed(WM_KEYUP,'W') || consumed(WM_LBUTTONDOWN) || consumed(WM_LBUTTONUP))
            throw std::runtime_error("Invisible tools swallowed gameplay input");
    };
    for (int i=0; i<128; ++i) {
        toggle(true);
        const auto stale=state.toolsEpoch;
        if (!state.toolsOpen()) throw std::runtime_error("F10 repeat closed tools");
        gameplay(); // first panel still being built
        toggle(false);
        state.presentedTools(stale); // submission finished after closing
        gameplay();
        toggle(true);
        state.presentedTools(stale); // or after an immediate reopen
        gameplay();

        if (consumed(WM_KEYDOWN,'W') || consumed(WM_KEYDOWN,VK_CONTROL) || consumed(WM_RBUTTONDOWN))
            throw std::runtime_error("Pending menu took a gameplay press");
        state.presentedTools(state.toolsEpoch);
        input.cursor.show(window,arrow); // the hidden host cannot become foreground
        if (!consumed(WM_MOUSEMOVE) || !consumed(WM_KEYDOWN,VK_CONTROL,1u<<24) ||
            consumed(WM_KEYUP,VK_CONTROL) || consumed(WM_KEYDOWN,'W',1u<<30) ||
            consumed(WM_KEYUP,'W') || consumed(WM_RBUTTONUP))
            throw std::runtime_error("A gameplay release was lost while F10 was visible");
        RAWMOUSE packet{};
        packet.usButtonFlags=RI_MOUSE_RIGHT_BUTTON_UP;
        if (input.consumeRawMouse(packet,true))
            throw std::runtime_error("Queued raw gameplay release swallowed by F10");
        packet.usButtonFlags=RI_MOUSE_LEFT_BUTTON_DOWN;
        if (!consumed(WM_LBUTTONDOWN) || !input.consumeRawMouse(packet,true))
            throw std::runtime_error("Menu click leaked into gameplay");
        if (i%2) toggle(false);
        else state.closeTools(); // X or unload, before the window thread wakes up
        state.presentedTools(stale);
        if (consumed(WM_MOUSEMOVE) || !consumed(WM_KEYUP,VK_CONTROL,1u<<24) ||
            !consumed(WM_LBUTTONUP))
            throw std::runtime_error("Close did not return control at the correct input edge");
        packet.usButtonFlags=RI_MOUSE_LEFT_BUTTON_UP;
        packet.lLastX=10;
        if (input.consumeRawMouse(packet,false))
            throw std::runtime_error("Release packet swallowed the first camera movement");
        input.sync(window,false,arrow,false);
        if (input.cursor.window() || input.take().count)
            throw std::runtime_error("Stale cursor or clicks after close");
        gameplay();
    }
}

void run() {
    Host host;
    if (!host.window) throw std::runtime_error("Could not initialize test host");
#ifdef TD_INPUT_LOG
    traceTest(host.window);
#endif
    cursorTest(host.window,false);
    cursorTest(host.window,true);
    buttonTest();
    rawDispatchTest(host.window);
    shortcutTest(host.window);
    rapidCloseTest(host.window);
    expectedWindow = host.window;
    if (!watchSwapChains(frame)) throw std::runtime_error("DXGI registration failed");
    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter> warp;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> direct, other;
    check(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)));
    check(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)));
    check(D3D12CreateDevice(warp.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)));
    D3D12_COMMAND_QUEUE_DESC q{};
    check(device->CreateCommandQueue(&q, IID_PPV_ARGS(&direct)));
    check(device->CreateCommandQueue(&q, IID_PPV_ARGS(&other)));
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = 640;
    desc.Height = 480;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferCount = 2;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<IDXGISwapChain1> created;
    check(factory->CreateSwapChainForHwnd(direct.Get(), host.window, &desc, nullptr, nullptr, &created));
    ComPtr<IDXGISwapChain3> chain;
    check(created.As(&chain));
    check(chain->Present(0, DXGI_PRESENT_TEST));
    if (draws) throw std::runtime_error("A DXGI test present submitted a frame");

    auto present = [&](ID3D12CommandQueue* queue, bool extended) {
        ComPtr<ID3D12Resource> target;
        check(chain->GetBuffer(chain->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&target)));
        expectedQueue = queue;
        expectedBuffer = target.Get();
        const auto before = draws;
        DXGI_PRESENT_PARAMETERS params{};
        check(extended ? chain->Present1(0, 0, &params) : chain->Present(0, 0));
        if (draws != before + 1)
            throw std::runtime_error(std::format("Expected one draw on frame {}", before + 1));
    };
    // Simulate the host abandoning a callback. The next frame must draw,
    // and ResizeBuffers must be able to release every old back buffer.
    if (!setjmp(interrupted))
    {
        interruptDraw = true;
        chain->Present(0, 0);
        check(E_FAIL);
    }

    present(direct.Get(), false);

    if (!setjmp(interrupted))
    {
        DXGI_PRESENT_PARAMETERS params{};
        interruptDraw = true;
        chain->Present1(0, 0, &params);
        check(E_FAIL);
    }

    for (unsigned i = 0; i < 6; ++i) present(direct.Get(), (i % 2) != 0);
    check(chain->ResizeBuffers(2, 800, 600, DXGI_FORMAT_UNKNOWN, 0));
    present(direct.Get(), true);
    UINT nodes[] = {1, 1};
    IUnknown* queues[] = {other.Get(), other.Get()};
    check(chain->ResizeBuffers1(2, 640, 480, DXGI_FORMAT_UNKNOWN, 0, nodes, queues));
    present(other.Get(), false);
    check(device->GetDeviceRemovedReason());
}
} // namespace

int main() {
    try { run(); }
    catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
