#pragma once

#include <cstdint>
#include <functional>
#include <utility>

#include "Core/Math/Vector3.h"
#include "Editor/Tools/EnvironmentToolTypes.h"

namespace Aether::Editor
{

// CPU-only brush math shared by terrain sculpt/paint, vegetation density and
// water region editing. Supports circular/square shapes and constant/linear/
// smooth falloff in [0, 1].
class EnvironmentBrush
{
public:
    using GridVisitor = std::function<void(uint32_t x, uint32_t z, float weight)>;

    static float FalloffWeight(
        float distance, float radius, BrushFalloff falloff) noexcept;

    static std::pair<int32_t, int32_t> IndexRange(
        float lo, float hi, float spacing, uint32_t resolution) noexcept;

    static void ForEachGridSample(
        float centerX, float centerZ,
        const EnvironmentBrushSettings& settings,
        uint32_t resolution, float worldSize,
        const Math::Vector3& origin,
        const GridVisitor& visitor);

    static std::size_t CountAffectedSamples(
        float centerX, float centerZ,
        const EnvironmentBrushSettings& settings,
        uint32_t resolution, float worldSize,
        const Math::Vector3& origin);
};

} // namespace Aether::Editor
