#pragma once

#include "overlay.h"
#include <d3d12.h>

struct ImGuiContext;

struct RestoreContext
{
    ImGuiContext* previous = ImGui::GetCurrentContext();

    ~RestoreContext()
    {
        ImGui::SetCurrentContext(previous);
    }
};

class PanelFrame;

struct MaterialView
{
    enum : int32_t
    {
        diffuseColor = 16
    };

    volatile LONG* mode{};
    LONG previous{};

    bool fullbright();
    void setFullbright(bool enabled);
};

// One renderer per swap chain. The back buffer is borrowed only for the
// duration of submit(); no references to swap-chain resources survive resize.
class Renderer
{
  public:
    Renderer() = default;
    Renderer(Renderer&) = delete;

    Renderer& operator=(Renderer&) = delete;
    ~Renderer();
    void reset();

    bool failed()
    {
        return error;
    }

    // True only when this buffer received the supplied tools panel.
    bool submit(ID3D12CommandQueue* queue, ID3D12Resource* buffer, OverlayFrame& frame, Camera& camera,
        Options& options, PanelFrame* panels = nullptr);

  private:
    struct Frame
    {
        ID3D12CommandAllocator* allocator{};
        ID3D12GraphicsCommandList* commands{};
        ID3D12Resource* wires{};
        Wire* mapped{};
        uint32_t capacity{};
        uint64_t completion{};
    };

    Frame frames[3];
    uint64_t submitted{};
    DXGI_FORMAT format{DXGI_FORMAT_UNKNOWN};
    ID3D12Device* device{};
    ID3D12CommandQueue* queue{};
    ID3D12DescriptorHeap* rtvs{};
    ID3D12DescriptorHeap* fonts{};
    ID3D12RootSignature* wireRoot{};
    ID3D12PipelineState* wirePipeline{};
    ID3D12Fence* fence{};
    ImGuiContext* context{};
    bool error{};

    bool initialize(ID3D12CommandQueue* gameQueue, DXGI_FORMAT targetFormat);
    bool prepareWires(Frame& frame, uint32_t count);
    bool fail(HRESULT result);
};
