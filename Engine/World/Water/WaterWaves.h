#pragma once

#include "Core/Math/Vector3.h"
#include "World/Water/WaterTypes.h"

namespace Aether::World
{

// OW-014: deterministic Gerstner wave evaluation shared by CPU mesh
// generation, buoyancy queries and shader-side surface animation.
class WaterWaves
{
public:
    static constexpr float kGravity = 9.81f;

    // Deterministic sample of one wave component at horizontal position (x,z).
    // outDisplacement is relative to the still water plane; outNormal points up.
    // outJacobian <= 0 indicates a folded crest (foam candidate).
    static void SampleWave(
        float x, float z, const WaterWave& wave, float timeSeconds,
        Math::Vector3& outDisplacement, Math::Vector3& outNormal,
        float& outJacobian) noexcept;

    // Accumulates all four components. Results are deterministic for identical
    // (x, z, timeSeconds, params) and independent of call order.
    static void Sample(
        float x, float z, const WaterWaveParams& params,
        Math::Vector3& outDisplacement, Math::Vector3& outNormal,
        float& outCrestSteepness) noexcept;

    // Fast height-only query: still water level plus wave elevation.
    static float HeightAt(
        float x, float z, const WaterWaveParams& params) noexcept;

    // Elevation relative to still water level.
    static float ElevationAt(
        float x, float z, const WaterWaveParams& params) noexcept;

    // Clamps wave steepness so the horizontal displacement never self-folds.
    static float SafeSteepness(const WaterWave& wave) noexcept;
};

} // namespace Aether::World
