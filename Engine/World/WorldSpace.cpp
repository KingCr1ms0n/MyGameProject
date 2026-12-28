#include "World/WorldSpace.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Aether::World
{

namespace
{

constexpr uint32_t kBias32 = 0x80000000u;

int32_t FloorToCell(float value, float cellSize) noexcept
{
    return static_cast<int32_t>(std::floor(value / cellSize));
}

} // namespace

WorldSpace::WorldSpace(float cellSize, float hlodCellSize,
    float originShiftThreshold) noexcept
    : m_cellSize(std::max(1.0f, cellSize)),
      m_hlodCellSize(std::max(m_cellSize, hlodCellSize)),
      m_originShiftThreshold(std::max(m_cellSize, originShiftThreshold))
{
}

CellId WorldSpace::ToCellId(CellCoord coord) noexcept
{
    // Wrap in 32-bit arithmetic so negative coordinates stay in [0, 2^32-1]
    // and never spill into the neighbouring half of the packed 64-bit key.
    const uint32_t x = static_cast<uint32_t>(coord.X) + kBias32 + 1u;
    const uint32_t z = static_cast<uint32_t>(coord.Z) + kBias32 + 1u;
    return CellId((static_cast<uint64_t>(x) << 32) | static_cast<uint64_t>(z));
}

CellCoord WorldSpace::FromCellId(CellId id) noexcept
{
    if (!id.IsValid())
    {
        return {};
    }
    const uint64_t value = id.Value();
    const uint32_t x = static_cast<uint32_t>(value >> 32);
    const uint32_t z = static_cast<uint32_t>(value & 0xFFFFFFFFULL);
    return { static_cast<int32_t>(x - kBias32 - 1u),
             static_cast<int32_t>(z - kBias32 - 1u) };
}

CellCoord WorldSpace::CellAt(const Math::Vector3& localPos) const noexcept
{
    return { FloorToCell(localPos.X, m_cellSize),
             FloorToCell(localPos.Z, m_cellSize) };
}

CellId WorldSpace::CellIdAt(const Math::Vector3& localPos) const noexcept
{
    return ToCellId(CellAt(localPos));
}

CellCoord WorldSpace::GlobalCellAt(const Math::Vector3& absolutePos) const noexcept
{
    return CellAt(absolutePos - m_originOffset);
}

Math::Vector3 WorldSpace::CellCenter(CellCoord coord) const noexcept
{
    return {
        (static_cast<float>(coord.X) + 0.5f) * m_cellSize,
        0.0f,
        (static_cast<float>(coord.Z) + 0.5f) * m_cellSize
    };
}

std::vector<CellCoord> WorldSpace::CellsInRadius(
    const Math::Vector3& localPos, float radius) const
{
    std::vector<CellCoord> result;
    if (radius < 0.0f)
    {
        return result;
    }
    const int32_t minX = FloorToCell(localPos.X - radius, m_cellSize);
    const int32_t maxX = FloorToCell(localPos.X + radius, m_cellSize);
    const int32_t minZ = FloorToCell(localPos.Z - radius, m_cellSize);
    const int32_t maxZ = FloorToCell(localPos.Z + radius, m_cellSize);
    const float radiusSq = radius * radius;
    for (int32_t z = minZ; z <= maxZ; ++z)
    {
        for (int32_t x = minX; x <= maxX; ++x)
        {
            const Math::Vector3 center = CellCenter({ x, z });
            const float dx = center.X - localPos.X;
            const float dz = center.Z - localPos.Z;
            if (dx * dx + dz * dz <= radiusSq + m_cellSize * m_cellSize * 0.5f)
            {
                result.push_back({ x, z });
            }
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}

bool WorldSpace::NeedsOriginShift(const Math::Vector3& cameraPos) const noexcept
{
    return std::max(std::abs(cameraPos.X), std::abs(cameraPos.Z)) >=
           m_originShiftThreshold;
}

Math::Vector3 WorldSpace::ShiftOrigin(const Math::Vector3& cameraPos) noexcept
{
    const float shiftX = std::trunc(cameraPos.X / m_cellSize) * m_cellSize;
    const float shiftZ = std::trunc(cameraPos.Z / m_cellSize) * m_cellSize;
    const Math::Vector3 delta{ shiftX, 0.0f, shiftZ };
    m_originOffset = m_originOffset + delta;
    return delta;
}

} // namespace Aether::World
