#pragma once

#include <cstdint>
#include <vector>

#include "Core/Math/Vector3.h"

namespace Aether::World
{

struct HLODLevel
{
    uint32_t Level = 0;
    float MaxDistance = 0.0f;
    float MinScreenSize = 0.0f;
};

// Contract header for hierarchical LOD selection used by World Partition and
// Wave B environment systems.
class IHLODSelector
{
public:
    virtual ~IHLODSelector() = default;
    virtual uint32_t SelectLevel(float distance, float screenSize) const noexcept = 0;
};

class DistanceHLODSelector final : public IHLODSelector
{
public:
    explicit DistanceHLODSelector(std::vector<HLODLevel> levels = DefaultLevels());
    uint32_t SelectLevel(float distance, float screenSize) const noexcept override;
    const std::vector<HLODLevel>& GetLevels() const noexcept { return m_levels; }
    static std::vector<HLODLevel> DefaultLevels();

private:
    std::vector<HLODLevel> m_levels;
};

} // namespace Aether::World
