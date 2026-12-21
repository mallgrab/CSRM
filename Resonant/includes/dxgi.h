#pragma once

#include "renderer.h"
#include <dxgi1_4.h>

using DxgiPresent = HRESULT (STDMETHODCALLTYPE *)(IDXGISwapChain*, UINT, UINT);
using DxgiPresent1 = HRESULT (STDMETHODCALLTYPE *)(IDXGISwapChain1*, UINT, UINT, DXGI_PRESENT_PARAMETERS*);
using DxgiResize = HRESULT (STDMETHODCALLTYPE *)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using DxgiResize1 = HRESULT (STDMETHODCALLTYPE *)(IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT, UINT*,
    IUnknown**);
using DxgiCreateSwap = HRESULT (STDMETHODCALLTYPE *)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*,
    IDXGISwapChain**);
using DxgiCreateHwnd = HRESULT (STDMETHODCALLTYPE *)(IDXGIFactory2*, IUnknown*, HWND, DXGI_SWAP_CHAIN_DESC1*,
    DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);

// The game's DXGI swap-chain creation argument is the presenting DIRECT
// queue, not the D3D12 device. Keep it associated with that exact swap chain.
struct __declspec(uuid("02360ef5-0eda-4090-a633-14f56aef7970")) Display final : IUnknown
{
    volatile LONG references{1};
    ID3D12CommandQueue* queue;
    Renderer renderer;
    HWND window{};

    explicit Display(ID3D12CommandQueue* gameQueue) : queue(gameQueue)
    {
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override
    {
        if (!out)
            return E_POINTER;

        *out = nullptr;

        if (iid != IID_IUnknown && iid != __uuidof(Display))
            return E_NOINTERFACE;

        *out = this;
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return InterlockedIncrement(&references);
    }

    ULONG STDMETHODCALLTYPE Release() override;
};

enum DxgiMethod
{
    factoryCreateSwapChain = 10,
    factoryCreateSwapChainForHwnd = 15,
    chainPresent = 8,
    chainPresent1 = 22,
    chainResizeBuffers = 13,
    chainResizeBuffers1 = 39
};

// Called before the host presents. The queue and current back buffer are
// borrowed for this call; the renderer is owned by the swap chain.
using FrameCallback = void (*)(Renderer&, ID3D12CommandQueue*, ID3D12Resource*, HWND);
bool watchSwapChains(FrameCallback callback);
