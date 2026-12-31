#pragma once

#include <cstdint>
#include <vector>

#include "Core/Math/Vector3.h"
#include "Core/Math/Vector4.h"
#include "Renderer/Instancing/InstanceTypes.h"
#include "World/Terrain/ITerrainQuery.h"
#include "World/Vegetation/VegetationDensityMap.h"
#include "World/Vegetation/VegetationScatter.h"
#include "World/Vegetation/VegetationTypes.h"

namespace Aether::World
{

struct VegetationSystemConfig
{
    float CellSize = 64.0f;
    float MaxCullDistance = 160.0f;
    float ScreenSizeThreshold = 0.0f;
    uint32_t MaxDrawCalls = 32u;
    bool WindEnabled = true;
    bool LodCrossfadeEnabled = true;
    bool CollisionEnabled = false;
    VegetationScatterConfig Scatter;
    VegetationWindParams Wind;
};

// OW-013: Cell-streamed vegetation system built on ITerrainQuery and the
// OW-012 generic instancing contract. Cell activation regenerates a
// deterministic instance set; deactivation removes it so instance counts
// return to zero after a cell unloads.
class VegetationSystem
{
public:
    void Initialize(const ITerrainQuery* terrain,
        const VegetationDensityMap* densityMap,
        std::vector<VegetationSpecies> species,
        const VegetationSystemConfig& config = {});
    void Shutdown() noexcept;
    bool IsInitialized() const noexcept { return m_terrain != nullptr; }

    void ActivateCell(uint32_t cellId, int32_t cellX, int32_t cellZ);
    void DeactivateCell(uint32_t cellId);

    // Recomputes LOD levels, crossfade alpha and draw-call counts.
    void Update(const Math::Vector3& cameraPosition, float timeSeconds = 0.0f);

    // Emits renderer-agnostic InstanceSource entries in batch order and
    // configures per-type culling rules for InstanceBatchBuilder.
    void BuildInstanceSources(std::vector<Renderer::InstanceSource>& out,
        Renderer::InstanceCullingConfig* culling = nullptr) const;
    // One Vector4 per emitted instance: (windPhase, lodAlpha, windStrength,
    // collidableFlag), matching the order of BuildInstanceSources().
    std::vector<Math::Vector4> BuildGpuWindData() const;

    const std::vector<VegetationBatch>& GetBatches() const noexcept { return m_batches; }
    const VegetationStats& GetStats() const noexcept { return m_stats; }
    // Increments whenever LOD batches / ordered instance buffers are rebuilt.
    uint32_t GetBatchRevision() const noexcept { return m_batchRevision; }
    // Minimum camera displacement (m) before LOD/batch rebuilding; 0 = every move.
    void SetLodRebuildDistance(float distance) noexcept { m_lodRebuildDistance = distance; }
    const VegetationSystemConfig& GetConfig() const noexcept { return m_config; }
    std::vector<VegetationInstance> GetCollidableInstances() const;
    std::vector<VegetationInstance> GetInteractableInstances() const;
    uint32_t GetCellInstanceCount(uint32_t cellId) const noexcept;

private:
    void RebuildBatches();

    const ITerrainQuery* m_terrain = nullptr;
    const VegetationDensityMap* m_densityMap = nullptr;
    std::vector<VegetationSpecies> m_species;
    VegetationSystemConfig m_config;
    std::vector<std::pair<uint32_t, std::vector<VegetationInstance>>> m_cellInstances;
    std::vector<VegetationBatch> m_batches;
    std::vector<VegetationInstance> m_orderedInstances;
    std::vector<Math::Vector4> m_gpuWindData;
    VegetationStats m_stats;
    Math::Vector3 m_cameraPosition{ 0.0f, 0.0f, 0.0f };
    Math::Vector3 m_lastCameraPosition{ 0.0f, 0.0f, 0.0f };
    float m_timeSeconds = 0.0f;
    float m_lodRebuildDistance = 0.0f;
    uint32_t m_batchRevision = 0;
    bool m_dirty = true;
};

} // namespace Aether::World
