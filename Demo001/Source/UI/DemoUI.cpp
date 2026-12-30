#include "Demo001/Source/UI/DemoUI.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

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

namespace Aether::Demo001
{

// Hides ImGui/D3D12 types from DemoUI.h. The 32-slot shader-visible heap is
// allocated through the engine RHI and handed to ImGui_ImplDX12_Init so the
// backend can allocate/free descriptor slots for the font atlas (and any future
// user textures) without OW-026 ImGui::RegisterUserTexture assertions.
struct DemoUI::ImGuiSrvState
{
    std::unique_ptr<RHI::RHIDescriptorHeap> Heap;
    std::vector<bool> Used;

    static void Alloc(
        ::ImGui_ImplDX12_InitInfo* info,
        ::D3D12_CPU_DESCRIPTOR_HANDLE* outCpu,
        ::D3D12_GPU_DESCRIPTOR_HANDLE* outGpu)
    {
        auto* self = static_cast<ImGuiSrvState*>(info->UserData);
        if (!self || !self->Heap)
        {
            return;
        }
        const auto it = std::find(self->Used.begin(), self->Used.end(), false);
        if (it == self->Used.end())
        {
            AETHER_LOG_ERROR("DemoUI", "ImGui SRV descriptor heap exhausted");
            *outCpu = { 0 };
            *outGpu = { 0 };
            return;
        }
        *it = true;
        const uint32_t index = static_cast<uint32_t>(std::distance(self->Used.begin(), it));
        const RHI::RHIDescriptorHandle cpu = self->Heap->GetCPUHandle(index);
        const RHI::RHIDescriptorHandle gpu = self->Heap->GetGPUHandle(index);
        *outCpu = D3D12_CPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(cpu.CPUHandle) };
        *outGpu = D3D12_GPU_DESCRIPTOR_HANDLE{ static_cast<SIZE_T>(gpu.GPUHandle) };
    }

    static void Free(
        ::ImGui_ImplDX12_InitInfo* info,
        ::D3D12_CPU_DESCRIPTOR_HANDLE cpu,
        ::D3D12_GPU_DESCRIPTOR_HANDLE)
    {
        auto* self = static_cast<ImGuiSrvState*>(info->UserData);
        if (!self || !self->Heap)
        {
            return;
        }
        const auto& base = self->Heap->GetCPUHandle(0);
        const uint64_t stride = self->Heap->GetDescriptorSize();
        if (cpu.ptr < base.CPUHandle || stride == 0)
        {
            return;
        }
        const std::size_t index = static_cast<std::size_t>((cpu.ptr - base.CPUHandle) / stride);
        if (index < self->Used.size())
        {
            self->Used[index] = false;
        }
    }
};

DemoUI::DemoUI() = default;

DemoUI::~DemoUI()
{
    Shutdown();
}

bool DemoUI::Initialize(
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
        AETHER_LOG_ERROR("DemoUI", "DemoUI requires D3D12 and a valid Win32 window");
        return false;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr; // Keep generated files on the F: drive.

    // Runtime-only system font: C:\Windows\Fonts\msyh.ttc (Microsoft YaHei,
    // shipped with Windows). Never copied into the repository or game package.
    constexpr const char* kSystemChineseFont = "C:\\Windows\\Fonts\\msyh.ttc";
    if (!io.Fonts->AddFontFromFileTTF(
            kSystemChineseFont, 18.0f, nullptr, io.Fonts->GetGlyphRangesChineseFull()))
    {
        AETHER_LOG_WARNING("DemoUI", "Failed to load system font ", kSystemChineseFont,
            "; falling back to default ImGui font");
    }

    auto srv = std::make_unique<ImGuiSrvState>();
    RHI::RHIDescriptorHeapDesc heapDesc{};
    heapDesc.Type = RHI::RHIDescriptorHeapType::CBV_SRV_UAV;
    heapDesc.Capacity = 32;
    heapDesc.ShaderVisible = true;
    srv->Heap = device.CreateDescriptorHeap(heapDesc);
    if (!srv->Heap)
    {
        AETHER_LOG_ERROR("DemoUI", "Failed to create ImGui SRV descriptor heap");
        ImGui::DestroyContext();
        return false;
    }
    srv->Used.assign(heapDesc.Capacity, false);

    if (!ImGui_ImplWin32_Init(window.GetHandle()))
    {
        AETHER_LOG_ERROR("DemoUI", "ImGui_ImplWin32_Init failed");
        srv->Heap.reset();
        ImGui::DestroyContext();
        return false;
    }

    auto& nativeDevice = static_cast<RHI::D3D12Device&>(device);
    auto& nativeQueue = static_cast<RHI::D3D12CommandQueue&>(queue);
    auto& nativeHeap = static_cast<RHI::D3D12DescriptorHeap&>(*srv->Heap);

    ImGui_ImplDX12_InitInfo initInfo{};
    initInfo.Device = nativeDevice.GetNativeDevice();
    initInfo.CommandQueue = nativeQueue.GetNativeQueue();
    initInfo.NumFramesInFlight = static_cast<int>(RHI::RHIContext::kFramesInFlight);
    initInfo.RTVFormat = RHI::D3D12Compat::ToDXGI(rtvFormat);
    initInfo.DSVFormat = RHI::D3D12Compat::ToDXGI(dsvFormat);
    initInfo.SrvDescriptorHeap = nativeHeap.GetNativeHeap();
    initInfo.UserData = srv.get();
    initInfo.SrvDescriptorAllocFn = &ImGuiSrvState::Alloc;
    initInfo.SrvDescriptorFreeFn = &ImGuiSrvState::Free;

    if (!ImGui_ImplDX12_Init(&initInfo))
    {
        AETHER_LOG_ERROR("DemoUI", "ImGui_ImplDX12_Init failed");
        ImGui_ImplWin32_Shutdown();
        srv->Heap.reset();
        ImGui::DestroyContext();
        return false;
    }

    m_srvState = std::move(srv);
    m_window = &window;
    m_window->SetWndProcHook([](HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) -> bool
    {
        return ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam) != 0;
    });

    m_initialized = true;
    AETHER_LOG_INFO("DemoUI", "Dear ImGui initialized (DX12 + Win32, CJK system font)");
    return true;
}

void DemoUI::NewFrame()
{
    if (!m_initialized)
    {
        return;
    }
    ImGui_ImplWin32_NewFrame();
    ImGuiIO& io = ImGui::GetIO();
    io.FontGlobalScale = std::clamp(io.DisplaySize.y / 900.0f, 1.0f, 1.6f);
    ImGui::NewFrame();
    ImGui_ImplDX12_NewFrame();
}

void DemoUI::Render(RHI::RHICommandList& commandList)
{
    if (!m_initialized)
    {
        return;
    }
    DrawPanels();
    ImGui::Render();
    ImDrawData* drawData = ImGui::GetDrawData();
    if (!drawData || drawData->CmdListsCount == 0)
    {
        return;
    }
    commandList.SetDescriptorHeap(*m_srvState->Heap, 0);
    auto& nativeList = static_cast<RHI::D3D12CommandList&>(commandList);
    ImGui_ImplDX12_RenderDrawData(drawData, nativeList.GetNativeList());
}

void DemoUI::Shutdown()
{
    if (!m_initialized)
    {
        return;
    }
    m_initialized = false;
    ImGui_ImplDX12_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    if (m_window)
    {
        m_window->SetWndProcHook(nullptr);
        m_window = nullptr;
    }
    if (m_srvState)
    {
        m_srvState->Used.clear();
        m_srvState->Heap.reset();
        m_srvState.reset();
    }
}

void DemoUI::BindData(
    Scene::World* world,
    Scene::EntityId player,
    const Gameplay::InteractionSystem* interactions,
    Gameplay::InventorySystem* inventory,
    const Gameplay::CraftingSystem* crafting)
{
    m_data.BindData(world, player, interactions, inventory, crafting);
}

bool DemoUI::IsInventoryOpen() const noexcept
{
    return m_data.IsInventoryOpen();
}

bool DemoUI::IsPaused() const noexcept
{
    return m_data.IsPaused();
}

bool DemoUI::IsDead() const noexcept
{
    return m_data.IsDead();
}

void DemoUI::ToggleInventory()
{
    m_data.ToggleInventory();
}

void DemoUI::TogglePause()
{
    m_data.TogglePause();
}

void DemoUI::DrawPanels()
{
    m_hud.Draw(m_data);
    m_inventoryPanel.Draw(m_data);
    m_pauseMenu.Draw(m_data);
    m_deathOverlay.Draw(m_data);
}

} // namespace Aether::Demo001
