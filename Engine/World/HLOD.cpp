#include "World/HLOD.h"

#include <algorithm>

namespace Aether::World
{

std::vector<HLODLevel> DistanceHLODSelector::DefaultLevels()
{
    return {
        { 0, 64.0f, 0.0f },
        { 1, 256.0f, 0.0f },
        { 2, 1024.0f, 0.0f }
    };
}

DistanceHLODSelector::DistanceHLODSelector(std::vector<HLODLevel> levels)
    : m_levels(std::move(levels))
{
    std::sort(m_levels.begin(), m_levels.end(),
        [](const HLODLevel& a, const HLODLevel& b) { return a.MaxDistance < b.MaxDistance; });
    if (m_levels.empty())
    {
        m_levels = DefaultLevels();
    }
}

uint32_t DistanceHLODSelector::SelectLevel(
    float distance, float screenSize) const noexcept
{
    uint32_t selected = m_levels.front().Level;
    for (const auto& level : m_levels)
    {
        if (distance <= level.MaxDistance)
        {
            selected = level.Level;
            break;
        }
        selected = level.Level;
    }
    for (const auto& level : m_levels)
    {
        if (screenSize > 0.0f && screenSize < level.MinScreenSize &&
            level.Level > selected)
        {
            selected = level.Level;
        }
    }
    return selected;
}

} // namespace Aether::World
