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
class CharacterStatsSystem
{
public:
    static constexpr float kStaminaDrainPerSecond = 18.0f;
    static constexpr float kStaminaRegenPerSecond = 12.0f;
    static constexpr float kHungerDrainPerSecond = 0.6f;
    static constexpr float kThirstDrainPerSecond = 0.9f;

    void Update(Scene::World& world, Scene::EntityId owner,
                const StatsUpdateContext& context) const;
};

} // namespace Aether::Gameplay
