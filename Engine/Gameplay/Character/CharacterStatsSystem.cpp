#include "Gameplay/Character/CharacterStatsSystem.h"

#include "Core/Math/MathUtils.h"
#include "Scene/Component/CharacterComponent.h"
#include "Scene/Component/CharacterStatsComponent.h"
#include "Scene/Component/InventoryComponent.h"
#include "Scene/World.h"

namespace Aether::Gameplay
{

float CharacterStatsSystem::CarrySpeedFactor(
    float carryWeight, float maxCarryWeight) noexcept
{
    if (maxCarryWeight <= 0.0f || carryWeight <= 0.0f)
    {
        return 1.0f;
    }
    const float ratio = carryWeight / maxCarryWeight;
    if (ratio <= kCarrySpeedPenaltyStart)
    {
        return 1.0f;
    }
    const float span = 1.0f - kCarrySpeedPenaltyStart;
    const float t = Math::Clamp((ratio - kCarrySpeedPenaltyStart) / span, 0.0f, 1.0f);
    return 1.0f - t * (1.0f - kMinCarrySpeedFactor);
}

void CharacterStatsSystem::ResetForNewGame(
    Scene::World& world, Scene::EntityId owner)
{
    auto* stats = world.GetComponent<Scene::CharacterStatsComponent>(owner);
    if (stats == nullptr)
    {
        return;
    }
    stats->Health = stats->MaxHealth;
    stats->Stamina = stats->MaxStamina;
    stats->Hunger = stats->MaxHunger;
    stats->Thirst = stats->MaxThirst;
    stats->SprintExhausted = false;
    if (const auto* character = world.GetComponent<Scene::CharacterComponent>(owner))
    {
        stats->MovementSpeed = character->WalkSpeed;
    }
}

void CharacterStatsSystem::Update(Scene::World& world, Scene::EntityId owner,
                                  const StatsUpdateContext& context) const
{
    auto* stats = world.GetComponent<Scene::CharacterStatsComponent>(owner);
    if (stats == nullptr || !stats->Enabled)
    {
        return;
    }

    const float dt = Math::Clamp(context.DeltaTime, 0.0f, 3600.0f);
    const float scale = Math::Clamp(context.ExternalDrainScale, 0.0f, 100.0f);
    const bool wantsSprint = context.Sprinting && context.Moving;

    // M8-04: exhaustion latch clears only after enough recovery, so a held
    // Shift key cannot alternate between Run and Walk around zero stamina.
    if (stats->SprintExhausted && stats->Stamina >= kSprintResumeThreshold)
    {
        stats->SprintExhausted = false;
    }
    const bool sprinting = wantsSprint && !stats->SprintExhausted &&
        stats->Stamina > 0.0f;

    stats->Stamina += sprinting
        ? -kStaminaDrainPerSecond * dt
        : kStaminaRegenPerSecond * dt;
    stats->Hunger -= kHungerDrainPerSecond * scale * dt;
    stats->Thirst -= kThirstDrainPerSecond * scale * dt;

    stats->Stamina = Math::Clamp(stats->Stamina, 0.0f, stats->MaxStamina);
    stats->Hunger = Math::Clamp(stats->Hunger, 0.0f, stats->MaxHunger);
    stats->Thirst = Math::Clamp(stats->Thirst, 0.0f, stats->MaxThirst);
    if (stats->Stamina <= 0.0f && wantsSprint)
    {
        stats->SprintExhausted = true;
    }

    // Low-state penalty: starvation and dehydration drain Health continuously.
    float healthDrain = 0.0f;
    if (stats->Hunger <= 0.0f) healthDrain += kLowStatHealthDrainPerSecond;
    if (stats->Thirst <= 0.0f) healthDrain += kLowStatHealthDrainPerSecond;
    stats->Health = Math::Clamp(
        stats->Health - healthDrain * dt, 0.0f, stats->MaxHealth);

    float carryFactor = 1.0f;
    if (const auto* inventory = world.GetComponent<Scene::InventoryComponent>(owner))
    {
        float carry = 0.0f;
        for (const auto& slot : inventory->Slots)
        {
            if (slot.Count > 0)
            {
                carry += static_cast<float>(slot.Count) * slot.Weight;
            }
        }
        stats->CarryWeight = carry;
        carryFactor = CarrySpeedFactor(carry, inventory->MaxCarryWeight);
    }

    if (const auto* character = world.GetComponent<Scene::CharacterComponent>(owner))
    {
        if (character->Enabled)
        {
            const bool useRunSpeed = context.Moving && !stats->SprintExhausted &&
                (sprinting ||
                 character->State == Scene::CharacterComponent::MovementState::Run);
            stats->MovementSpeed =
                (useRunSpeed ? character->RunSpeed : character->WalkSpeed) * carryFactor;
        }
    }
}

} // namespace Aether::Gameplay
