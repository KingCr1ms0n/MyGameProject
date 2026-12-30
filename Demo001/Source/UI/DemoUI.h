#pragma once

#include <memory>

#include "Demo001/Source/UI/DeathOverlay.h"
#include "Demo001/Source/UI/HudPanel.h"
#include "Demo001/Source/UI/InventoryPanel.h"
#include "Demo001/Source/UI/PauseMenu.h"
#include "Demo001/Source/UI/UiDataBinding.h"
#include "Platform/Windows/Win32Window.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHITypes.h"

namespace Aether
{
namespace Scene { class World; }
namespace Gameplay { class InteractionSystem; class InventorySystem; class CraftingSystem; }
}

namespace Aether::Demo001
{

// Demo001 HUD / Inventory / Interaction prompt / Pause overlay.
// Owns the Dear ImGui context and the Win32 + DX12 backends (mirroring
// Editor::ImGuiRenderer), plus the Chinese system font loaded at runtime.
//
// Gameplay values are NEVER cached here: DemoUI forwards every read to
// UiDataBinding, which reads ECS components and InteractionSystem live.
// PauseMenu only toggles GameTimeComponent::Paused via UiDataBinding.
class DemoUI
{
public:
    DemoUI();
    ~DemoUI();

    DemoUI(const DemoUI&) = delete;
    DemoUI& operator=(const DemoUI&) = delete;

    bool Initialize(RHI::RHIDevice& device, RHI::RHICommandQueue& queue,
                    Win32Window& window, RHI::RHIFormat rtvFormat,
                    RHI::RHIFormat dsvFormat);
    void NewFrame();
    void Render(RHI::RHICommandList& commandList); // called by RHIContext::SetFrameOverlay
    void Shutdown();

    void BindData(Scene::World* world, Scene::EntityId player,
                  const Gameplay::InteractionSystem* interactions,
                  Gameplay::InventorySystem* inventory,
                  const Gameplay::CraftingSystem* crafting = nullptr);

    bool IsInventoryOpen() const noexcept; // application blocks look input when true
    bool IsPaused() const noexcept;        // reads GameTimeComponent::Paused
    bool IsDead() const noexcept;          // M8-04: derived from CharacterStatsComponent::Health
    void ToggleInventory();                // Tab / I forwarded by the application
    void TogglePause();                    // Esc forwarded by the application

    bool IsInitialized() const noexcept { return m_initialized; }
    UiDataBinding& GetDataBinding() noexcept { return m_data; }
    const UiDataBinding& GetDataBinding() const noexcept { return m_data; }

private:
    struct ImGuiSrvState; // defined in DemoUI.cpp; hides ImGui/D3D12 types from this header
    void DrawPanels();

    UiDataBinding m_data;
    HudPanel m_hud;
    InventoryPanel m_inventoryPanel;
    PauseMenu m_pauseMenu;
    DeathOverlay m_deathOverlay;
    std::unique_ptr<ImGuiSrvState> m_srvState;
    Win32Window* m_window = nullptr;
    bool m_initialized = false;
};

} // namespace Aether::Demo001
