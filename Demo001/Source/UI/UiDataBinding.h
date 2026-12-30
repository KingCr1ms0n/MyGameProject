#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <utility>

#include "Core/Math/Vector3.h"
#include "Gameplay/Interaction/InteractionSystem.h"
#include "Gameplay/Inventory/InventorySystem.h"
#include "Scene/Component/CharacterStatsComponent.h"
#include "Scene/Component/GameTimeComponent.h"
#include "Scene/Component/InventoryComponent.h"
#include "Scene/EntityId.h"

namespace Aether::Scene
{
class World;
}

namespace Aether::Demo001
{

// Pure CPU data-binding layer for Demo001 UI. No ImGui / RHI / Win32 types are
// included here so the binding invariants can be exercised by GTest without
// creating a GPU device or an ImGui context.
//
// Invariants (GameplayContracts.md section 4):
//   - HUD values are read live from CharacterStatsComponent & GameTimeComponent.
//   - 20 slots mirror InventoryComponent::Slots one-to-one, in order.
//   - Interaction prompt comes from InteractionSystem::GetCurrentCandidate().
//   - IsPaused() reads GameTimeComponent::Paused; TogglePause() flips only that
//     field. Time advancement is exclusively owned by GameTimeSystem.
//   - Inventory open/close is the only pure UI state; notifications are UI-only
//     feedback strings and never hold gameplay values.
class UiDataBinding
{
public:
    struct HudSnapshot
    {
        float Health = 0.0f;
        float MaxHealth = 0.0f;
        float Stamina = 0.0f;
        float MaxStamina = 0.0f;
        float Hunger = 0.0f;
        float MaxHunger = 0.0f;
        float Thirst = 0.0f;
        float MaxThirst = 0.0f;
        float MovementSpeed = 0.0f;
        float CarryWeight = 0.0f;
        float MaxCarryWeight = 0.0f;
        int   Year = 2026;
        int   Month = 12;
        int   Day = 29;
        int   Hour = 10;
        int   Minute = 0;
        int   Second = 0;
        double GameSeconds = 0.0;
        float TimeScale = 1.0f;
        bool  Paused = false;
        bool  HasStats = false;
        bool  HasTime = false;
    };

    struct SlotView
    {
        uint32_t    Index = 0;
        std::string Id;
        std::string Name;
        std::string Description;
        std::string Category;
        std::string IconPath; // relative Content path from InventoryItem; empty = default icon
        uint32_t    Count = 0;
        float       Weight = 0.0f;
        bool        Occupied = false;
    };

    struct InteractionPromptView
    {
        bool                     HasPrompt = false;
        std::string              Prompt;
        float                    Distance = 0.0f;
        Scene::InteractionKind   Kind = Scene::InteractionKind::None;
    };

    void BindData(Scene::World* world, Scene::EntityId player,
                  const Gameplay::InteractionSystem* interactions,
                  Gameplay::InventorySystem* inventory) noexcept;

    Scene::World* GetWorld() const noexcept { return m_world; }
    Scene::EntityId GetPlayer() const noexcept { return m_player; }
    const Gameplay::InteractionSystem* GetInteractionSystem() const noexcept { return m_interactions; }
    Gameplay::InventorySystem* GetInventorySystem() const noexcept { return m_inventory; }

    // Fresh reads on every call; no cached gameplay state inside the UI.
    HudSnapshot ReadHud() const noexcept;
    std::array<SlotView, Scene::InventoryComponent::kSlotCount> ReadSlots() const;
    InteractionPromptView ReadInteractionPrompt() const;
    static std::string FormatGameTime(const HudSnapshot& hud);

    bool IsInventoryOpen() const noexcept { return m_inventoryOpen; }
    void ToggleInventory() noexcept { m_inventoryOpen = !m_inventoryOpen; }
    void SetInventoryOpen(bool open) noexcept { m_inventoryOpen = open; }

    bool IsPaused() const noexcept;
    void TogglePause() noexcept;

    // Delegates to InventorySystem::DropItem; updates only the UI toast string.
    bool DropSlot(uint32_t slotIndex, const Math::Vector3& worldPosition);
    // M8-03: delegates to InventorySystem::UseConsumable; updates only the toast.
    bool UseSlot(uint32_t slotIndex);
    Math::Vector3 GetDropPosition() const noexcept;

    const std::string& GetLastNotification() const noexcept { return m_notification; }
    void SetNotification(std::string message) { m_notification = std::move(message); }
    void ClearNotification() noexcept { m_notification.clear(); }

private:
    Scene::World* m_world = nullptr;
    Scene::EntityId m_player = Scene::EntityId::Invalid();
    const Gameplay::InteractionSystem* m_interactions = nullptr;
    Gameplay::InventorySystem* m_inventory = nullptr;
    bool m_inventoryOpen = false;
    std::string m_notification;
};

} // namespace Aether::Demo001
