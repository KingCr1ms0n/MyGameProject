#include "World/Water/WaterBuoyancy.h"

#include <algorithm>
#include <cmath>

#include "World/Water/WaterWaves.h"

namespace Aether::World
{

WaterBuoyancyResult WaterBuoyancy::Evaluate(
    const Math::Vector3& bodyPosition,
    const Math::Vector3& bodyVelocity,
    float volume,
    float mass,
    const WaterConfig& config,
    const WaterWaveParams& waves) noexcept
{
    WaterBuoyancyResult result;
    (void)mass;
    if (volume <= 0.0f) return result;

    Math::Vector3 displacement;
    Math::Vector3 normal;
    float crest = 0.0f;
    WaterWaves::Sample(bodyPosition.X, bodyPosition.Z, waves,
        displacement, normal, crest);
    const float surfaceHeight = waves.WaterLevel + displacement.Y;
    result.WaterSurfaceHeight = surfaceHeight;
    result.Displacement = displacement;
    result.WaveNormal = normal;

    // Approximate the body as a sphere of equal volume to derive a smooth
    // submersion fraction from its center height.
    const float radius = std::cbrt(volume * 3.0f / (4.0f * 3.14159265358979323846f));
    const float submersion = std::clamp(
        (surfaceHeight - bodyPosition.Y + radius) / (2.0f * radius), 0.0f, 1.0f);
    result.SubmersionRatio = submersion;
    result.IsSubmerged = submersion > 0.0f;
    if (!result.IsSubmerged) return result;

    const float displacedMass = config.BuoyancyDensity * volume * submersion;
    const float buoyancy = displacedMass * WaterWaves::kGravity;
    // Damp upward motion while leaving gravity-driven sinking unassisted.
    const float damping = -std::max(bodyVelocity.Y, 0.0f) *
        config.BuoyancyLinearDrag * displacedMass;
    // Wave slope adds a small horizontal surge force.
    result.Force = {
        normal.X * buoyancy * 0.25f,
        buoyancy + damping,
        normal.Z * buoyancy * 0.25f
    };
    return result;
}

} // namespace Aether::World
