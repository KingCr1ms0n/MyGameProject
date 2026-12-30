#pragma once

#include "Scene/EntityId.h"

namespace Aether::Scene
{
class World;
}

namespace Aether::Gameplay
{

struct StatsUpdateContext
{
    float DeltaTime = 0.0f;
    bool  Sprinting = false;
    bool  Moving = false;
    float ExternalDrainScale = 1.0f;
};

// Updates the authoritative CharacterStatsComponent on an entity. UI only
// reads the component and never keeps a parallel copy.
//
// M8-04 survival rules:
//   - Sprinting drains Stamina; reaching zero sets SprintExhausted, which forces
//     walking until Stamina recovers to kSprintResumeThreshold.
//   - Carry weight above kCarrySpeedPenaltyStart of MaxCarryWeight scales
//     MovementSpeed down to kMinCarrySpeedFactor at the limit.
//   - Hunger or Thirst at zero continuously drains Health.
class CharacterStatsSystem
{
public:
    static constexpr float kStaminaDrainPerSecond = 18.0f;
    static constexpr float kStaminaRegenPerSecond = 12.0f;
    static constexpr float kSprintResumeThreshold = 25.0f;
    static constexpr float kHungerDrainPerSecond = 0.6f;
    static constexpr float kThirstDrainPerSecond = 0.9f;
    static constexpr float kLowStatHealthDrainPerSecond = 2.5f;
    static constexpr float kCarrySpeedPenaltyStart = 0.70f;
    static constexpr float kMinCarrySpeedFactor = 0.55f;

    void Update(Scene::World& world, Scene::EntityId owner,
                const StatsUpdateContext& context) const;

    // Movement speed multiplier from carry weight / max carry weight.
    static float CarrySpeedFactor(float carryWeight, float maxCarryWeight) noexcept;

    // Restores all vital stats to their configured maxima and clears the
    // exhaustion latch. Used by new-game and death reset; does not mutate the
    // inventory (InventorySystem::ClearInventory handles that separately).
    static void ResetForNewGame(Scene::World& world, Scene::EntityId owner);
};

} // namespace Aether::Gameplay
