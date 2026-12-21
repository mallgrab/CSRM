#include "dxgi.h"

#include <safetyhook.hpp>
#include "sync.h"
#include "input_trace.h"

static FrameCallback render{};
static SRWLOCK renderMutex{};

ULONG STDMETHODCALLTYPE Display::Release()
{
    ULONG left = InterlockedDecrement(&references);

    if (!left)
    {
        // GetPrivateData returns a reference, so no draw or resize can still be active.
        if (queue)
            queue->Release();

        delete this;
    }

    return left;
}

static Display* displayFor(IDXGISwapChain* chain)
{
    Display* display = nullptr;
    UINT size = sizeof(display);

    if (FAILED(chain->GetPrivateData(__uuidof(Display), &size, &display)))
        return nullptr;

    return display;
}

static void drawFrame(IDXGISwapChain* chain, UINT flags)
{
    if (flags & DXGI_PRESENT_TEST)
        return;

    Display* display = displayFor(chain);

    if (!display)
        return;

    IDXGISwapChain3* current = nullptr;
    ID3D12Resource* buffer = nullptr;

    // The host can unwind out of a Present callback. Use Windows termination
    // handlers so neither the render lock nor a back-buffer reference survives.
    AcquireSRWLockExclusive(&renderMutex);
    __try
    {
        if (!display->renderer.failed() && display->queue &&
            SUCCEEDED(chain->QueryInterface(IID_PPV_ARGS(&current))) &&
            SUCCEEDED(current->GetBuffer(current->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&buffer))))
            render(display->renderer, display->queue, buffer, display->window);
    }
    __finally
    {
        if (buffer)
            buffer->Release();

        ReleaseSRWLockExclusive(&renderMutex);

        if (current)
            current->Release();

        display->Release();

#ifdef TD_INPUT_LOG
        if (AbnormalTermination())
            traceNote("draw-interrupted");
#endif
    }
}

static SafetyHookInline createSwap, createHwnd, present, present1, resize, resize1;
static thread_local bool presenting{};

static HRESULT STDMETHODCALLTYPE onPresent(IDXGISwapChain* chain, UINT sync, UINT flags)
{
    DxgiPresent original = (DxgiPresent)present.trampoline().address();

    if (presenting)
        return original(chain, sync, flags);

    presenting = true;
    __try
    {
        drawFrame(chain, flags);
        return original(chain, sync, flags);
    }
    __finally
    {
        presenting = false;
    }
}

static HRESULT STDMETHODCALLTYPE onPresent1(
    IDXGISwapChain1* chain, UINT sync, UINT flags, DXGI_PRESENT_PARAMETERS* params)
{
    DxgiPresent1 original = (DxgiPresent1)present1.trampoline().address();

    if (presenting)
        return original(chain, sync, flags, params);

    presenting = true;
    __try
    {
        drawFrame(chain, flags);
        return original(chain, sync, flags, params);
    }
    __finally
    {
        presenting = false;
    }
}

static HRESULT STDMETHODCALLTYPE onResize(
    IDXGISwapChain* chain, UINT count, UINT width, UINT height, DXGI_FORMAT format, UINT flags)
{
    if (Display* display = displayFor(chain))
    {
        ScopedLock lock(renderMutex);
        display->renderer.reset();
        display->Release();
    }

    DxgiResize original = (DxgiResize)resize.trampoline().address();
    return original(chain, count, width, height, format, flags);
}

static HRESULT STDMETHODCALLTYPE onResize1(IDXGISwapChain3* chain, UINT count, UINT width, UINT height,
    DXGI_FORMAT format, UINT flags, UINT* nodes, IUnknown** queues)
{
    Display* display = displayFor(chain);

    if (display)
    {
        ScopedLock lock(renderMutex);
        display->renderer.reset();
    }

    DxgiResize1 original = (DxgiResize1)resize1.trampoline().address();
    HRESULT hr = original(chain, count, width, height, format, flags, nodes, queues);

    if (display && SUCCEEDED(hr))
    {
        ScopedLock lock(renderMutex);

        if (queues && count)
        {
            // A successful ResizeBuffers1 may replace the presenting queue.
            // A multi-node chain with distinct queues needs separate fences.
            ID3D12CommandQueue* next = nullptr;

            if (queues[0])
                queues[0]->QueryInterface(IID_PPV_ARGS(&next));

            for (UINT i = 1; i < count; i++)
                if (next && queues[i] != queues[0])
                {
                    next->Release();
                    next = nullptr;
                    break;
                }

            if (display->queue)
                display->queue->Release();

            display->queue = next;
        }
    }

    if (display)
        display->Release();

    return hr;
}

// DXGI COM method slots are fixed by the Windows SDK. Only the creation
// callbacks are installed at startup; presentation uses the actual game chain.
static bool method(void* object, uint32_t slot, void* callback, SafetyHookInline& hook)
{
    void* target = (*(void***)object)[slot];
    hook = safetyhook::create_inline(target, callback, SafetyHookInline::StartDisabled);
    return hook && hook.enable().has_value();
}

static void attach(IUnknown* argument, IDXGISwapChain* chain)
{
    if (!argument || !chain)
        return;

    Display* existing = displayFor(chain);

    if (existing)
    {
        existing->Release();
        return;
    }

    ID3D12CommandQueue* queue;

    if (FAILED(argument->QueryInterface(IID_PPV_ARGS(&queue))))
        return;

    IDXGISwapChain3* current;

    if (queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT ||
        FAILED(chain->QueryInterface(IID_PPV_ARGS(&current))))
    {
        queue->Release();
        return;
    }

    static bool ready = method(current, chainPresent, (void*)onPresent, present) &&
                        method(current, chainPresent1, (void*)onPresent1, present1) &&
                        method(current, chainResizeBuffers, (void*)onResize, resize) &&
                        method(current, chainResizeBuffers1, (void*)onResize1, resize1);

    if (!ready)
        OutputDebugStringA("[Resonant] Failed to register DXGI presentation callbacks.\n");

    // Transfer the QueryInterface reference to the swap chain's private data.
    Display* display = new Display(queue);

    if (ready && SUCCEEDED(current->GetHwnd(&display->window)) && display->window &&
        SUCCEEDED(chain->SetPrivateDataInterface(__uuidof(Display), display)))
        OutputDebugStringA("[Resonant] Connected to the game's D3D12 command queue.\n");

    display->Release();
    current->Release();
}

static HRESULT STDMETHODCALLTYPE onCreateSwap(
    IDXGIFactory* self, IUnknown* device, DXGI_SWAP_CHAIN_DESC* desc, IDXGISwapChain** out)
{
    DxgiCreateSwap original = (DxgiCreateSwap)createSwap.trampoline().address();
    HRESULT hr = original(self, device, desc, out);

    if (SUCCEEDED(hr) && out)
        attach(device, *out);

    return hr;
}

static HRESULT STDMETHODCALLTYPE onCreateHwnd(IDXGIFactory2* self, IUnknown* device, HWND window,
    DXGI_SWAP_CHAIN_DESC1* desc, DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen, IDXGIOutput* output,
    IDXGISwapChain1** out)
{
    DxgiCreateHwnd original = (DxgiCreateHwnd)createHwnd.trampoline().address();
    HRESULT hr = original(self, device, window, desc, fullscreen, output, out);

    if (SUCCEEDED(hr) && out)
        attach(device, *out);

    return hr;
}

bool watchSwapChains(FrameCallback callback)
{
    // Retrieve the shared factory methods without creating a dummy device,
    // queue, swap chain or window. The game's actual queue arrives at creation.
    IDXGIFactory2* factory;

    if (!callback || FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
        return false;

    render = callback;

    bool ready = method(factory, factoryCreateSwapChain, (void*)onCreateSwap, createSwap) &&
                 method(factory, factoryCreateSwapChainForHwnd, (void*)onCreateHwnd, createHwnd);
    factory->Release();
    return ready;
}
