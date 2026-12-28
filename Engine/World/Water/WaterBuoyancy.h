#pragma once

#include "Core/Math/Vector3.h"
#include "World/Water/WaterTypes.h"

namespace Aether::World
{

// OW-014: Archimedes buoyancy with linear vertical damping, evaluated against
// the animated Gerstner surface. Kept physics-engine agnostic so AetherWorld
// never links AetherPhysics; callers pass the resulting impulse to
// PhysicsWorld::ApplyImpulse.
class WaterBuoyancy
{
public:
    static WaterBuoyancyResult Evaluate(
        const Math::Vector3& bodyPosition,
        const Math::Vector3& bodyVelocity,
        float volume,
        float mass,
        const WaterConfig& config,
        const WaterWaveParams& waves) noexcept;

    // Converts a decaying force to an impulse and forwards it to any callable
    // accepting (Scene::EntityId, const Math::Vector3&) — e.g. PhysicsWorld.
    template <typename EntityId, typename ApplyImpulseFn>
    static void Apply(
        EntityId entityId,
        const WaterBuoyancyResult& result,
        float deltaTime,
        ApplyImpulseFn&& applyImpulse)
    {
        if (!result.IsSubmerged || deltaTime <= 0.0f) return;
        applyImpulse(entityId, result.Force * deltaTime);
    }
};

} // namespace Aether::World
