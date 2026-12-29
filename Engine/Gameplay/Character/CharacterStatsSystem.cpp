#include "Gameplay/Character/CharacterStatsSystem.h"

#include "Core/Math/MathUtils.h"
#include "Scene/Component/CharacterComponent.h"
#include "Scene/Component/CharacterStatsComponent.h"
#include "Scene/Component/InventoryComponent.h"
#include "Scene/World.h"

namespace Aether::Gameplay
{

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
    const bool running = context.Sprinting && context.Moving;

    stats->Stamina += running
        ? -kStaminaDrainPerSecond * dt
        : kStaminaRegenPerSecond * dt;
    stats->Hunger -= kHungerDrainPerSecond * scale * dt;
    stats->Thirst -= kThirstDrainPerSecond * scale * dt;

    stats->Health = Math::Clamp(stats->Health, 0.0f, stats->MaxHealth);
    stats->Stamina = Math::Clamp(stats->Stamina, 0.0f, stats->MaxStamina);
    stats->Hunger = Math::Clamp(stats->Hunger, 0.0f, stats->MaxHunger);
    stats->Thirst = Math::Clamp(stats->Thirst, 0.0f, stats->MaxThirst);

    if (const auto* character = world.GetComponent<Scene::CharacterComponent>(owner))
    {
        if (character->Enabled)
        {
            const bool useRunSpeed = context.Moving &&
                (context.Sprinting ||
                 character->State == Scene::CharacterComponent::MovementState::Run);
            stats->MovementSpeed = useRunSpeed ? character->RunSpeed : character->WalkSpeed;
        }
    }

    // Read-only mirror of the inventory weight, also kept current by InventorySystem.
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
    }
}

} // namespace Aether::Gameplay
