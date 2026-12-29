#include "Editor/UI/ImGuiRenderer.h"

#include <algorithm>
#include <cstring>

#include "Core/Logging/Log.h"
#include "RHI/D3D12/CommandList/D3D12CommandList.h"
#include "RHI/D3D12/CommandQueue/D3D12CommandQueue.h"
#include "RHI/D3D12/Descriptor/D3D12DescriptorHeap.h"
#include "RHI/D3D12/Device/D3D12Device.h"
#include "RHI/D3D12/D3D12Compat.h"
#include "RHI/RHIContext.h"
#include "imgui.h"
#include "imgui_impl_dx12.h"
#include "imgui_impl_win32.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(
    HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace Aether::Editor
{

ImGuiRenderer::~ImGuiRenderer()
{
    Shutdown();
}

bool ImGuiRenderer::Initialize(
    RHI::RHIDevice& device,
    RHI::RHICommandQueue& queue,
    Win32Window& window,
    RHI::RHIFormat rtvFormat,
    RHI::RHIFormat dsvFormat)
{
    if (m_initialized)
    {
        return true;
    }
    if (device.GetBackend() != RHI::RHIBackend::D3D12 || !window.GetHandle())
    {
        AETHER_LOG_ERROR("EditorUI", "ImGui renderer requires D3D12 and a valid Win32 window");
        return false;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr; // Keep all generated files on the F: drive.

    RHI::RHIDescriptorHeapDesc heapDesc{};
    heapDesc.Type = RHI::RHIDescriptorHeapType::CBV_SRV_UAV;
    heapDesc.Capacity = 256;
    heapDesc.ShaderVisible = true;
    m_srvHeap = device.CreateDescriptorHeap(heapDesc);
    if (!m_srvHeap)
    {
        AETHER_LOG_ERROR("EditorUI", "Failed to create ImGui SRV descriptor heap");
        ImGui::DestroyContext();
        return false;
    }
    m_srvUsed.assign(heapDesc.Capacity, false);

    if (!ImGui_ImplWin32_Init(window.GetHandle()))
    {
        AETHER_LOG_ERROR("EditorUI", "ImGui_ImplWin32_Init failed");
        m_srvHeap.reset();
        ImGui::DestroyContext();
        return false;
    }

    auto& nativeDevice = static_cast<RHI::D3D12Device&>(device);
    auto& nativeQueue = static_cast<RHI::D3D12CommandQueue&>(queue);
    auto& nativeHeap = static_cast<RHI::D3D12DescriptorHeap&>(*m_srvHeap);

    ImGui_ImplDX12_InitInfo initInfo{};
    initInfo.Device = nativeDevice.GetNativeDevice();
    initInfo.CommandQueue = nativeQueue.GetNativeQueue();
    initInfo.NumFramesInFlight = static_cast<int>(RHI::RHIContext::kFramesInFlight);
    initInfo.RTVFormat = RHI::D3D12Compat::ToDXGI(rtvFormat);
    initInfo.DSVFormat = RHI::D3D12Compat::ToDXGI(dsvFormat);
    initInfo.SrvDescriptorHeap = nativeHeap.GetNativeHeap();
    initInfo.UserData = this;
    initInfo.SrvDescriptorAllocFn = &ImGuiRenderer::SrvAlloc;
    initInfo.SrvDescriptorFreeFn = &ImGuiRenderer::SrvFree;

    if (!ImGui_ImplDX12_Init(&initInfo))
    {
        AETHER_LOG_ERROR("EditorUI", "ImGui_ImplDX12_Init failed");
        ImGui_ImplWin32_Shutdown();
        m_srvHeap.reset();
        ImGui::DestroyContext();
        return false;
    }

    window.SetWndProcHook([](HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) -> bool
    {
        return ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam) != 0;
    });

    m_initialized = true;
    AETHER_LOG_INFO("EditorUI", "Dear ImGui initialized (DX12 + Win32 backend)");
    return true;
}

void ImGuiRenderer::Shutdown()
{
    if (!m_initialized)
    {
        return;
    }
    m_initialized = false;
    ImGui_ImplDX12_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    m_srvUsed.clear();
    m_srvHeap.reset();
}

void ImGuiRenderer::NewFrame()
{
    if (!m_initialized)
    {
        return;
    }
    ImGui_ImplWin32_NewFrame();
    ImGuiIO& io = ImGui::GetIO();
    // Keep the UI legible on high-resolution displays (e.g. 3440x1334).
    io.FontGlobalScale = std::clamp(io.DisplaySize.y / 900.0f, 1.0f, 1.6f);
    ImGui::NewFrame();
    ImGui_ImplDX12_NewFrame();
}

void ImGuiRenderer::Render(RHI::RHICommandList& commandList)
{
    if (!m_initialized)
    {
        return;
    }
    ImGui::Render();
    ImDrawData* drawData = ImGui::GetDrawData();
    if (!drawData || drawData->CmdListsCount == 0)
    {
        return;
    }
    commandList.SetDescriptorHeap(*m_srvHeap, 0);
    auto& nativeList = static_cast<RHI::D3D12CommandList&>(commandList);
    ImGui_ImplDX12_RenderDrawData(drawData, nativeList.GetNativeList());
}

void ImGuiRenderer::SrvAlloc(
    ::ImGui_ImplDX12_InitInfo* info,
    ::D3D12_CPU_DESCRIPTOR_HANDLE* outCpu,
    ::D3D12_GPU_DESCRIPTOR_HANDLE* outGpu)
{
    auto* self = static_cast<ImGuiRenderer*>(info->UserData);
    if (!self || !self->m_srvHeap)
    {
        return;
    }
    const auto it = std::find(self->m_srvUsed.begin(), self->m_srvUsed.end(), false);
    if (it == self->m_srvUsed.end())
    {
        AETHER_LOG_ERROR("EditorUI", "ImGui SRV descriptor heap exhausted");
        *outCpu = { 0 };
        *outGpu = { 0 };
        return;
    }
    const uint32_t index = static_cast<uint32_t>(std::distance(self->m_srvUsed.begin(), it));
    *it = true;
    const RHI::RHIDescriptorHandle cpu = self->m_srvHeap->GetCPUHandle(index);
    const RHI::RHIDescriptorHandle gpu = self->m_srvHeap->GetGPUHandle(index);
    *outCpu = D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(cpu.CPUHandle) };
    *outGpu = D3D12_GPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(gpu.GPUHandle) };
}

void ImGuiRenderer::SrvFree(
    ::ImGui_ImplDX12_InitInfo* info,
    ::D3D12_CPU_DESCRIPTOR_HANDLE cpu,
    ::D3D12_GPU_DESCRIPTOR_HANDLE)
{
    auto* self = static_cast<ImGuiRenderer*>(info->UserData);
    if (!self || !self->m_srvHeap)
    {
        return;
    }
    const auto& base = self->m_srvHeap->GetCPUHandle(0);
    const uint64_t stride = self->m_srvHeap->GetDescriptorSize();
    if (cpu.ptr < base.CPUHandle || stride == 0)
    {
        return;
    }
    const std::size_t index = static_cast<std::size_t>((cpu.ptr - base.CPUHandle) / stride);
    if (index < self->m_srvUsed.size())
    {
        self->m_srvUsed[index] = false;
    }
}

} // namespace Aether::Editor
