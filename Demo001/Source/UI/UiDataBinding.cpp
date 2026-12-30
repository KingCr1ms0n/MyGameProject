#include "Demo001/Source/UI/UiDataBinding.h"

#include <cstdio>

#include "Gameplay/Character/CharacterStatsSystem.h"
#include "Gameplay/Crafting/CraftingSystem.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/World.h"

namespace Aether::Demo001
{

void UiDataBinding::BindData(
    Scene::World* world,
    Scene::EntityId player,
    const Gameplay::InteractionSystem* interactions,
    Gameplay::InventorySystem* inventory,
    const Gameplay::CraftingSystem* crafting) noexcept
{
    m_world = world;
    m_player = player;
    m_interactions = interactions;
    m_inventory = inventory;
    m_crafting = crafting;
}

UiDataBinding::HudSnapshot UiDataBinding::ReadHud() const noexcept
{
    HudSnapshot hud;
    if (m_world && m_player.IsValid())
    {
        if (const auto* stats = m_world->GetComponent<Scene::CharacterStatsComponent>(m_player))
        {
            hud.HasStats = true;
            hud.Health = stats->Health;
            hud.MaxHealth = stats->MaxHealth;
            hud.Stamina = stats->Stamina;
            hud.MaxStamina = stats->MaxStamina;
            hud.Hunger = stats->Hunger;
            hud.MaxHunger = stats->MaxHunger;
            hud.Thirst = stats->Thirst;
            hud.MaxThirst = stats->MaxThirst;
            hud.MovementSpeed = stats->MovementSpeed;
            hud.CarryWeight = stats->CarryWeight;
            hud.SprintExhausted = stats->SprintExhausted;
            hud.Starving = stats->Hunger <= 0.0f;
            hud.Dehydrated = stats->Thirst <= 0.0f;
            hud.Dead = stats->Health <= 0.0f;
        }
        if (const auto* inventory = m_world->GetComponent<Scene::InventoryComponent>(m_player))
        {
            hud.MaxCarryWeight = inventory->MaxCarryWeight;
            hud.CarryPenalty = hud.CarryWeight >
                inventory->MaxCarryWeight * Gameplay::CharacterStatsSystem::kCarrySpeedPenaltyStart;
        }
        if (const auto* time = m_world->GetComponent<Scene::GameTimeComponent>(m_player))
        {
            hud.HasTime = true;
            hud.Year = time->Year;
            hud.Month = time->Month;
            hud.Day = time->Day;
            hud.Hour = time->Hour;
            hud.Minute = time->Minute;
            hud.Second = time->Second;
            hud.GameSeconds = time->GameSeconds;
            hud.TimeScale = time->TimeScale;
            hud.Paused = time->Paused;
        }
    }
    return hud;
}

std::array<UiDataBinding::SlotView, Scene::InventoryComponent::kSlotCount>
UiDataBinding::ReadSlots() const
{
    std::array<SlotView, Scene::InventoryComponent::kSlotCount> views{};
    const auto* inventory = (m_world && m_player.IsValid())
        ? m_world->GetComponent<Scene::InventoryComponent>(m_player)
        : nullptr;
    if (!inventory)
    {
        return views;
    }
    for (uint32_t i = 0; i < Scene::InventoryComponent::kSlotCount; ++i)
    {
        const auto& item = inventory->Slots[i];
        SlotView& view = views[i];
        view.Index = i;
        view.Id = item.Id;
        view.Name = item.Name;
        view.Description = item.Description;
        view.Category = item.Category;
        view.IconPath = item.IconPath;
        view.Count = item.Count;
        view.Weight = item.Weight;
        view.Occupied = item.Count > 0;
    }
    return views;
}

UiDataBinding::InteractionPromptView UiDataBinding::ReadInteractionPrompt() const
{
    InteractionPromptView view;
    const auto* candidate = m_interactions ? m_interactions->GetCurrentCandidate() : nullptr;
    if (candidate && !candidate->Prompt.empty())
    {
        view.HasPrompt = true;
        view.Prompt = candidate->Prompt;
        view.Distance = candidate->Distance;
        view.Kind = candidate->Kind;
    }
    return view;
}

std::string UiDataBinding::FormatGameTime(const HudSnapshot& hud)
{
    char buffer[64]{};
    std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d  %02d:%02d:%02d",
        hud.Year, hud.Month, hud.Day, hud.Hour, hud.Minute, hud.Second);
    return std::string(buffer);
}

bool UiDataBinding::IsPaused() const noexcept
{
    const auto* time = (m_world && m_player.IsValid())
        ? m_world->GetComponent<Scene::GameTimeComponent>(m_player)
        : nullptr;
    return time != nullptr && time->Paused;
}

void UiDataBinding::TogglePause() noexcept
{
    auto* time = (m_world && m_player.IsValid())
        ? m_world->GetComponent<Scene::GameTimeComponent>(m_player)
        : nullptr;
    if (time)
    {
        time->Paused = !time->Paused;
    }
}

bool UiDataBinding::DropSlot(uint32_t slotIndex, const Math::Vector3& worldPosition)
{
    if (!m_world || !m_player.IsValid() || !m_inventory)
    {
        m_notification = "无法丢弃：背包系统未绑定";
        return false;
    }
    if (slotIndex >= Scene::InventoryComponent::kSlotCount)
    {
        m_notification = "无法丢弃：无效槽位";
        return false;
    }
    const auto* inventory = m_world->GetComponent<Scene::InventoryComponent>(m_player);
    if (!inventory || inventory->Slots[slotIndex].Count == 0)
    {
        m_notification = "无法丢弃：槽位为空";
        return false;
    }
    const std::string name = inventory->Slots[slotIndex].Name;
    const uint32_t count = inventory->Slots[slotIndex].Count;
    if (!m_inventory->DropItem(*m_world, m_player, slotIndex, worldPosition))
    {
        m_notification = "丢弃失败：" + name;
        return false;
    }
    char suffix[32]{};
    std::snprintf(suffix, sizeof(suffix), " x%u", count);
    m_notification = "已丢弃 " + name + suffix;
    return true;
}

bool UiDataBinding::UseSlot(uint32_t slotIndex)
{
    if (!m_world || !m_player.IsValid() || !m_inventory)
    {
        m_notification = "无法使用：背包系统未绑定";
        return false;
    }
    std::string feedback;
    const bool ok = m_inventory->UseConsumable(
        *m_world, m_player, slotIndex, &feedback);
    m_notification = feedback.empty() ? "无法使用该物品" : std::move(feedback);
    return ok;
}

bool UiDataBinding::CraftRecipe(std::string_view recipeId)
{
    if (!m_world || !m_player.IsValid() || !m_inventory || !m_crafting)
    {
        m_notification = "无法制作：制作系统未绑定";
        return false;
    }
    std::string feedback;
    const bool ok = m_crafting->Craft(
        *m_world, m_player, *m_inventory, recipeId, &feedback);
    m_notification = feedback.empty() ? "制作失败" : std::move(feedback);
    return ok;
}

void UiDataBinding::SetDeathResetCallback(std::function<void()> callback)
{
    m_deathResetCallback = std::move(callback);
}

void UiDataBinding::ResetAfterDeath()
{
    if (m_deathResetCallback)
    {
        m_deathResetCallback();
        m_notification = "已回到庄园起点，状态与背包已重置";
    }
}

void UiDataBinding::SetSaveCallback(std::function<void()> callback)
{
    m_saveCallback = std::move(callback);
}

bool UiDataBinding::SaveProgress()
{
    if (!m_saveCallback)
    {
        m_notification = "无法保存：存档系统未绑定";
        return false;
    }
    m_saveCallback();
    m_notification = "进度已保存";
    return true;
}

void UiDataBinding::SetNewGameCallback(std::function<void()> callback)
{
    m_newGameCallback = std::move(callback);
}

void UiDataBinding::StartNewGame()
{
    if (!m_newGameCallback)
    {
        m_notification = "无法开始新游戏：系统未绑定";
        return;
    }
    m_newGameCallback();
    m_notification = "已开始新游戏，状态与背包已重置";
}

Math::Vector3 UiDataBinding::GetDropPosition() const noexcept
{
    const auto* transform = (m_world && m_player.IsValid())
        ? m_world->GetComponent<Scene::TransformComponent>(m_player)
        : nullptr;
    if (transform)
    {
        return Math::Vector3{
            transform->Position.X, transform->Position.Y + 0.25f, transform->Position.Z };
    }
    return Math::Vector3{ 0.0f, 0.25f, 0.0f };
}

} // namespace Aether::Demo001
