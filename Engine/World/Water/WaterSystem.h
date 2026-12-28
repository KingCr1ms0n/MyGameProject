#pragma once

#include <cstdint>
#include <vector>

#include "Core/Math/Vector3.h"
#include "World/Terrain/ITerrainQuery.h"
#include "World/Water/WaterTypes.h"

namespace Aether::World
{

// OW-014: Cell-streamed water surface system. Cell activation allocates a
// deterministic water tile; Update generates Gerstner-displaced surface
// geometry clipped against the OW-010 ITerrainQuery shoreline. Rendering is
// renderer-agnostic: consumers upload GetMesh() into a GPU buffer.
class WaterSystem
{
public:
    void Initialize(const ITerrainQuery* terrain,
        const WaterConfig& config = {});
    void Shutdown() noexcept;
    bool IsInitialized() const noexcept { return m_terrain != nullptr; }

    void ActivateCell(uint32_t cellId, int32_t cellX, int32_t cellZ);
    void DeactivateCell(uint32_t cellId);
    bool HasCell(uint32_t cellId) const noexcept;
    uint32_t GetCellCount() const noexcept { return static_cast<uint32_t>(m_cells.size()); }
    std::vector<uint32_t> GetCellIds() const;
    const WaterCell* FindCell(uint32_t cellId) const noexcept;

    // Rebuilds the active water surface for the given camera and time.
    void Update(const Math::Vector3& cameraPosition, float timeSeconds);

    const WaterMeshData& GetMesh() const noexcept { return m_mesh; }
    const WaterStats& GetStats() const noexcept { return m_stats; }
    const WaterConfig& GetConfig() const noexcept { return m_config; }
    const WaterWaveParams& GetWaveParams() const noexcept { return m_waveParams; }
    uint32_t GetRebuildCount() const noexcept { return m_rebuildCount; }

    WaterBuoyancyResult ComputeBuoyancy(
        const Math::Vector3& bodyPosition,
        const Math::Vector3& bodyVelocity,
        float volume,
        float mass) const noexcept;

private:
    void RebuildMesh(const Math::Vector3& cameraPosition);

    const ITerrainQuery* m_terrain = nullptr;
    WaterConfig m_config;
    WaterWaveParams m_waveParams;
    std::vector<WaterCell> m_cells;
    WaterMeshData m_mesh;
    WaterStats m_stats;
    Math::Vector3 m_cameraPosition{ 0.0f, 0.0f, 0.0f };
    float m_timeSeconds = 0.0f;
    uint32_t m_rebuildCount = 0;
    bool m_dirty = true;
};

} // namespace Aether::World
