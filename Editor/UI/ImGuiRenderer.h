#pragma once

#include <cstdint>
#include <d3d12.h>
#include <memory>
#include <vector>

#include "Platform/Windows/Win32Window.h"
#include "imgui_impl_dx12.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHITypes.h"

namespace Aether::Editor
{

// Owns the Dear ImGui context plus Win32/D3D12 backends. The ImGui SRV
// descriptor heap is allocated through the engine RHI so all GPU resources
// stay under the same backend-neutral creation path.
class ImGuiRenderer
{
public:
    ImGuiRenderer() = default;
    ~ImGuiRenderer();

    ImGuiRenderer(const ImGuiRenderer&) = delete;
    ImGuiRenderer& operator=(const ImGuiRenderer&) = delete;

    bool Initialize(
        RHI::RHIDevice& device,
        RHI::RHICommandQueue& queue,
        Win32Window& window,
        RHI::RHIFormat rtvFormat,
        RHI::RHIFormat dsvFormat);
    void Shutdown();
    bool IsInitialized() const noexcept { return m_initialized; }

    void NewFrame();
    // Must be called while the display render target is bound; binds the ImGui
    // SRV heap and records draw calls into the active RHI command list.
    void Render(RHI::RHICommandList& commandList);

private:
    static void SrvAlloc(
        ::ImGui_ImplDX12_InitInfo* info,
        ::D3D12_CPU_DESCRIPTOR_HANDLE* outCpu,
        ::D3D12_GPU_DESCRIPTOR_HANDLE* outGpu);
    static void SrvFree(
        ::ImGui_ImplDX12_InitInfo* info,
        ::D3D12_CPU_DESCRIPTOR_HANDLE cpu,
        ::D3D12_GPU_DESCRIPTOR_HANDLE gpu);

    std::unique_ptr<RHI::RHIDescriptorHeap> m_srvHeap;
    std::vector<bool> m_srvUsed;
    bool m_initialized = false;
};

} // namespace Aether::Editor
