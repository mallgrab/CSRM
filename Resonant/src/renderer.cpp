#include "renderer.h"
#include "panels.h"
#include "wire_vs.h"
#include "wire_ps.h"

#include <imgui.h>
#include <backends/imgui_impl_dx12.h>

bool MaterialView::fullbright()
{
    return mode && *mode == diffuseColor;
}

void MaterialView::setFullbright(bool enabled)
{
    if (!mode || enabled == fullbright())
        return;

    // Let the game draw its diffuse-color pass. Restore the previous view
    // only if another tool hasn't already selected a different one.
    if (enabled)
        previous = InterlockedExchange(mode, diffuseColor);
    else
        InterlockedCompareExchange(mode, previous, diffuseColor);
}

static void allocateFont(
    ImGui_ImplDX12_InitInfo* init, D3D12_CPU_DESCRIPTOR_HANDLE* cpu, D3D12_GPU_DESCRIPTOR_HANDLE* gpu)
{
    *cpu = init->SrvDescriptorHeap->GetCPUDescriptorHandleForHeapStart();
    *gpu = init->SrvDescriptorHeap->GetGPUDescriptorHandleForHeapStart();
}

static void freeFont(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE, D3D12_GPU_DESCRIPTOR_HANDLE)
{
    // The font occupies the sole descriptor until the heap is released.
}

static void transition(ID3D12GraphicsCommandList* commands, ID3D12Resource* buffer, D3D12_RESOURCE_STATES before,
    D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {buffer, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
    commands->ResourceBarrier(1, &barrier);
}

Renderer::~Renderer()
{
    reset();
}

bool Renderer::fail(HRESULT result)
{
    char message[96];
    snprintf(message, sizeof(message), "[Resonant] D3D12 render pass disabled: 0x%08lX\n", result);
    OutputDebugStringA(message);
    error = true;
    return false;
}

void Renderer::reset()
{
    // Only wait on teardown, never block the game on an in-flight frame.
    if (fence && fence->GetCompletedValue() < submitted)
        fence->SetEventOnCompletion(submitted, nullptr);

    if (context)
    {
        RestoreContext restore;

        if (restore.previous == context)
            restore.previous = nullptr;

        ImGui::SetCurrentContext(context);

        if (ImGui::GetIO().BackendRendererUserData)
            ImGui_ImplDX12_Shutdown();

        ImGui::DestroyContext(context);
        context = nullptr;
    }

    submitted = 0;
    error = false;

    for (uint32_t i = 0; i < _countof(frames); i++)
    {
        Frame& frame = frames[i];

        if (frame.commands)
            frame.commands->Release();

        if (frame.allocator)
            frame.allocator->Release();

        if (frame.wires)
            frame.wires->Release();

        frame = {};
    }

    if (wirePipeline)
    {
        wirePipeline->Release();
        wirePipeline = nullptr;
    }

    if (wireRoot)
    {
        wireRoot->Release();
        wireRoot = nullptr;
    }

    if (fence)
    {
        fence->Release();
        fence = nullptr;
    }

    if (rtvs)
    {
        rtvs->Release();
        rtvs = nullptr;
    }

    if (fonts)
    {
        fonts->Release();
        fonts = nullptr;
    }

    if (queue)
    {
        queue->Release();
        queue = nullptr;
    }

    if (device)
    {
        device->Release();
        device = nullptr;
    }
}

bool Renderer::initialize(ID3D12CommandQueue* gameQueue, DXGI_FORMAT targetFormat)
{
    reset();
    queue = gameQueue;
    queue->AddRef();
    format = targetFormat;

    HRESULT result = queue->GetDevice(IID_PPV_ARGS(&device));

    if (FAILED(result))
        return fail(result);

    result = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence));

    if (FAILED(result))
        return fail(result);

    for (uint32_t i = 0; i < _countof(frames); i++)
    {
        Frame& frame = frames[i];
        result = device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&frame.allocator));

        if (FAILED(result))
            return fail(result);

        result = device->CreateCommandList(
            0, D3D12_COMMAND_LIST_TYPE_DIRECT, frame.allocator, nullptr, IID_PPV_ARGS(&frame.commands));

        if (FAILED(result))
            return fail(result);

        result = frame.commands->Close();

        if (FAILED(result))
            return fail(result);
    }

    D3D12_DESCRIPTOR_HEAP_DESC desc{};
    desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    desc.NumDescriptors = (uint32_t)_countof(frames);
    result = device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&rtvs));

    if (FAILED(result))
        return fail(result);

    desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    desc.NumDescriptors = 1;
    desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    result = device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&fonts));

    if (FAILED(result))
        return fail(result);

    IMGUI_CHECKVERSION();
    context = ImGui::CreateContext();
    ImGui::SetCurrentContext(context);

    ImGuiIO& io = ImGui::GetIO();
    setupFonts(io);
    io.ConfigFlags |= ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoKeyboard;
    io.FontDefault = io.Fonts->Fonts.back();

    ImGui_ImplDX12_InitInfo info;
    info.Device = device;
    info.CommandQueue = queue;
    info.NumFramesInFlight = (int32_t)_countof(frames);
    info.RTVFormat = format;
    info.SrvDescriptorHeap = fonts;
    info.SrvDescriptorAllocFn = allocateFont;
    info.SrvDescriptorFreeFn = freeFont;

    if (!ImGui_ImplDX12_Init(&info) || !ImGui_ImplDX12_CreateDeviceObjects())
        return fail(E_FAIL);

    result = device->CreateRootSignature(0, wire_vs, sizeof(wire_vs), IID_PPV_ARGS(&wireRoot));

    if (FAILED(result))
        return fail(result);

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline{};
    pipeline.pRootSignature = wireRoot;
    pipeline.VS = {wire_vs, sizeof(wire_vs)};
    pipeline.PS = {wire_ps, sizeof(wire_ps)};
    pipeline.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pipeline.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pipeline.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pipeline.RasterizerState.DepthClipEnable = TRUE;
    pipeline.NumRenderTargets = 1;
    pipeline.RTVFormats[0] = format;
    pipeline.SampleDesc.Count = 1;
    pipeline.SampleMask = UINT32_MAX;

    D3D12_RENDER_TARGET_BLEND_DESC& blend = pipeline.BlendState.RenderTarget[0];
    blend.BlendEnable = TRUE;
    blend.SrcBlend = blend.SrcBlendAlpha = D3D12_BLEND_ONE;
    blend.DestBlend = blend.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOp = blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    result = device->CreateGraphicsPipelineState(&pipeline, IID_PPV_ARGS(&wirePipeline));

    if (FAILED(result))
        return fail(result);

    return true;
}

bool Renderer::prepareWires(Frame& frame, uint32_t count)
{
    if (count <= frame.capacity)
        return true;

    // The slot's fence has completed. Keep its upload buffer mapped until resize.
    if (frame.wires)
    {
        frame.wires->Release();
        frame.wires = nullptr;
    }

    frame.capacity = count + count / 2 + 128;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = frame.capacity * sizeof(Wire);
    desc.Height = desc.DepthOrArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    HRESULT result = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&frame.wires));

    if (FAILED(result))
        return fail(result);

    D3D12_RANGE noReads{};
    result = frame.wires->Map(0, &noReads, (void**)&frame.mapped);

    if (FAILED(result))
        return fail(result);

    return true;
}

bool Renderer::submit(ID3D12CommandQueue* gameQueue, ID3D12Resource* buffer, OverlayFrame& overlay, Camera& camera,
    Options& options, PanelFrame* panels)
{
    if (error || !buffer || !gameQueue)
        return false;

    if (!options.hud() && !panels && !*overlay.notice.text)
        return false;

    D3D12_RESOURCE_DESC desc = buffer->GetDesc();

    if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.SampleDesc.Count != 1 ||
        !(desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) || desc.Width < 256 || desc.Height < 160)
        return false;

    // Present and resize can run on different threads. Never leave a pointer
    // to the renderer's context in another thread's ImGui state.
    RestoreContext restore;

    if ((queue != gameQueue || format != desc.Format) && !initialize(gameQueue, desc.Format))
        return false;

    uint64_t index = submitted % _countof(frames);
    Frame& frame = frames[index];

    if (fence->GetCompletedValue() < frame.completion)
        return false;

    uint32_t lines = 0;

    if (options.collision && overlay.collision)
        lines = overlay.collision->lineCount;

    uint32_t needed = lines + overlay.triggers.drawCount(options);

    if (!prepareWires(frame, needed))
        return false;

    uint32_t edges = buildWires(frame.mapped, overlay, camera, options, lines);

    ImGui::SetCurrentContext(context);
    ImGui::GetIO().DisplaySize = {(float)desc.Width, (float)desc.Height};
    ImGui_ImplDX12_NewFrame();
    ImGui::NewFrame();

    if (panels && !panels->fits(ImGui::GetIO().DisplaySize))
        panels = nullptr;

    drawOverlay(overlay, camera, options);
    ImGui::Render();

    ImDrawData* data = ImGui::GetDrawData();
    int32_t hudVertices = data->TotalVtxCount;
    ImDrawData combined;

    if (panels)
    {
        combined = *data;
        panels->appendTo(combined, ImGui::GetIO().Fonts->TexID);
        data = &combined;
    }

    if (!edges && !data->TotalVtxCount)
        return false;

    D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvs->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr += index * device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    device->CreateRenderTargetView(buffer, nullptr, rtv);

    ID3D12GraphicsCommandList* cmd = frame.commands;
    HRESULT result = frame.allocator->Reset();

    if (FAILED(result))
        return fail(result);

    result = cmd->Reset(frame.allocator, nullptr);

    if (FAILED(result))
        return fail(result);

    transition(cmd, buffer, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    cmd->OMSetRenderTargets(1, &rtv, FALSE, nullptr);

    if (edges)
    {
        D3D12_VIEWPORT viewport{0, 0, (float)desc.Width, (float)desc.Height, 0, 1};
        D3D12_RECT scissor{0, 0, (LONG)desc.Width, (LONG)desc.Height};
        WireView view{viewport.Width * 0.5f, viewport.Height * 0.5f, hudScale(), lines};
        cmd->RSSetViewports(1, &viewport);
        cmd->RSSetScissorRects(1, &scissor);
        cmd->SetPipelineState(wirePipeline);
        cmd->SetGraphicsRootSignature(wireRoot);
        cmd->SetGraphicsRoot32BitConstants(0, 4, &view, 0);
        cmd->SetGraphicsRootShaderResourceView(1, frame.wires->GetGPUVirtualAddress());
        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        cmd->DrawInstanced(4, edges, 0, 0);
    }

    if (data->TotalVtxCount)
    {
        ID3D12DescriptorHeap* heaps[] = {fonts};
        cmd->SetDescriptorHeaps(1, heaps);
        ImGui_ImplDX12_RenderDrawData(data, cmd);
    }

    transition(cmd, buffer, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
    result = cmd->Close();

    if (FAILED(result))
        return fail(result);

    ID3D12CommandList* lists[] = {cmd};
    queue->ExecuteCommandLists(1, lists);
    result = queue->Signal(fence, submitted + 1);

    if (FAILED(result))
        return fail(result);

    submitted++;
    frame.completion = submitted;
    return data->TotalVtxCount > hudVertices;
}
