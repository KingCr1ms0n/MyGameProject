#pragma once

#include <cstdint>
#include <vector>

#include "Core/Math/Vector3.h"

namespace Aether::World
{

// Signed 2D grid coordinates in cell units (XZ plane, Y is up).
struct CellCoord
{
    int32_t X = 0;
    int32_t Z = 0;

    friend constexpr bool operator==(CellCoord, CellCoord) noexcept = default;
    friend constexpr auto operator<=>(CellCoord, CellCoord) noexcept = default;
};

// Stable 64-bit identity packed from signed CellCoord (bias 2^31 per axis).
class CellId
{
public:
    constexpr CellId() noexcept = default;
    constexpr explicit CellId(uint64_t value) noexcept : m_value(value) {}

    static constexpr CellId Invalid() noexcept { return CellId{}; }
    constexpr bool IsValid() const noexcept { return m_value != 0; }
    constexpr uint64_t Value() const noexcept { return m_value; }

    friend constexpr bool operator==(CellId, CellId) noexcept = default;
    friend constexpr auto operator<=>(CellId, CellId) noexcept = default;

private:
    uint64_t m_value = 0;
};

} // namespace Aether::World

namespace std
{
template <>
struct hash<Aether::World::CellId>
{
    size_t operator()(Aether::World::CellId id) const noexcept
    {
        return static_cast<size_t>(id.Value());
    }
};
} // namespace std

namespace Aether::World
{

// Contract header (frozen before Wave B parallel tasks).
// Defines cell/grid geometry, coordinate mapping and World Origin Shifting.
// All world positions are double-free of absolute precision drift: origin
// shifting always translates by an integer multiple of CellSize.
class WorldSpace
{
public:
    WorldSpace(float cellSize = 64.0f,
        float hlodCellSize = 256.0f,
        float originShiftThreshold = 4096.0f) noexcept;

    float GetCellSize() const noexcept { return m_cellSize; }
    float GetHlodCellSize() const noexcept { return m_hlodCellSize; }
    float GetOriginShiftThreshold() const noexcept { return m_originShiftThreshold; }
    const Math::Vector3& GetOriginOffset() const noexcept { return m_originOffset; }

    static CellId ToCellId(CellCoord coord) noexcept;
    static CellCoord FromCellId(CellId id) noexcept;

    // Maps a local (origin-shifted) world position to its cell.
    CellCoord CellAt(const Math::Vector3& localPos) const noexcept;
    CellId CellIdAt(const Math::Vector3& localPos) const noexcept;
    // Maps an absolute (unshifted) world position to its global cell.
    CellCoord GlobalCellAt(const Math::Vector3& absolutePos) const noexcept;
    Math::Vector3 CellCenter(CellCoord coord) const noexcept;

    // Returns all cells whose bounds intersect the XZ circle of given radius.
    std::vector<CellCoord> CellsInRadius(
        const Math::Vector3& localPos, float radius) const;

    // True when the camera has drifted beyond the origin-shift threshold.
    bool NeedsOriginShift(const Math::Vector3& cameraPos) const noexcept;

    // Shifts the world origin so the camera is close to (0,0,0). Returns the
    // delta that must be subtracted from absolute positions to obtain local
    // positions; repeated calls accumulate into GetOriginOffset().
    Math::Vector3 ShiftOrigin(const Math::Vector3& cameraPos) noexcept;
    void ResetOrigin() noexcept { m_originOffset = Math::Vector3::Zero(); }

private:
    float m_cellSize;
    float m_hlodCellSize;
    float m_originShiftThreshold;
    Math::Vector3 m_originOffset = Math::Vector3::Zero();
};

} // namespace Aether::World
