#include "World/Vegetation/VegetationSystem.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace Aether::World
{

namespace
{

struct GroupKey
{
    uint32_t SpeciesIndex = 0;
    uint32_t LodLevel = 0;
    constexpr bool operator==(const GroupKey& other) const noexcept
    {
        return SpeciesIndex == other.SpeciesIndex && LodLevel == other.LodLevel;
    }
    constexpr bool operator<(const GroupKey& other) const noexcept
    {
        return SpeciesIndex != other.SpeciesIndex
            ? SpeciesIndex < other.SpeciesIndex : LodLevel < other.LodLevel;
    }
};

} // namespace

void VegetationSystem::Initialize(const ITerrainQuery* terrain,
    const VegetationDensityMap* densityMap,
    std::vector<VegetationSpecies> species,
    const VegetationSystemConfig& config)
{
    Shutdown();
    m_terrain = terrain;
    m_densityMap = densityMap;
    m_species = std::move(species);
    m_config = config;
    m_config.Scatter.DensityMap = densityMap;
}

void VegetationSystem::Shutdown() noexcept
{
    m_terrain = nullptr;
    m_densityMap = nullptr;
    m_species.clear();
    m_cellInstances.clear();
    m_batches.clear();
    m_orderedInstances.clear();
    m_gpuWindData.clear();
    m_stats = {};
    m_batchRevision = 0;
}

void VegetationSystem::ActivateCell(uint32_t cellId, int32_t cellX, int32_t cellZ)
{
    if (!IsInitialized()) return;
    for (const auto& entry : m_cellInstances)
    {
        if (entry.first == cellId) return;
    }
    std::vector<VegetationInstance> instances;
    VegetationScatter::ScatterCell(*m_terrain, cellX, cellZ, m_config.CellSize,
        m_species, m_config.Scatter, instances);
    for (auto& instance : instances)
    {
        instance.CellId = cellId;
    }
    m_stats.InstanceCount += static_cast<uint32_t>(instances.size());
    m_cellInstances.emplace_back(cellId, std::move(instances));
    m_stats.ActiveCells = static_cast<uint32_t>(m_cellInstances.size());
    m_dirty = true;
}

void VegetationSystem::DeactivateCell(uint32_t cellId)
{
    for (auto it = m_cellInstances.begin(); it != m_cellInstances.end(); ++it)
    {
        if (it->first == cellId)
        {
            m_stats.InstanceCount -= static_cast<uint32_t>(it->second.size());
            m_cellInstances.erase(it);
            m_stats.ActiveCells = static_cast<uint32_t>(m_cellInstances.size());
            m_dirty = true;
            return;
        }
    }
}

uint32_t VegetationSystem::GetCellInstanceCount(uint32_t cellId) const noexcept
{
    for (const auto& entry : m_cellInstances)
    {
        if (entry.first == cellId) return static_cast<uint32_t>(entry.second.size());
    }
    return 0u;
}

void VegetationSystem::Update(const Math::Vector3& cameraPosition, float timeSeconds)
{
    m_cameraPosition = cameraPosition;
    m_timeSeconds = timeSeconds;
    const float dx = m_cameraPosition.X - m_lastCameraPosition.X;
    const float dy = m_cameraPosition.Y - m_lastCameraPosition.Y;
    const float dz = m_cameraPosition.Z - m_lastCameraPosition.Z;
    const float movedSq = dx * dx + dy * dy + dz * dz;
    const float thresholdSq = m_lodRebuildDistance * m_lodRebuildDistance;
    if (IsInitialized() && (m_dirty || movedSq >= thresholdSq))
    {
        RebuildBatches();
        m_dirty = false;
        m_lastCameraPosition = m_cameraPosition;
        ++m_batchRevision;
    }
}

void VegetationSystem::RebuildBatches()
{
    m_batches.clear();
    m_orderedInstances.clear();
    m_gpuWindData.clear();
    m_stats = {};

    if (!IsInitialized()) return;
    m_stats.ActiveCells = static_cast<uint32_t>(m_cellInstances.size());

    std::vector<std::pair<GroupKey, VegetationInstance>> grouped;
    grouped.reserve(m_stats.InstanceCount);
    for (const auto& [cellId, instances] : m_cellInstances)
    {
        (void)cellId;
        for (const VegetationInstance& instance : instances)
        {
            const VegetationSpecies& spec = m_species[instance.SpeciesIndex];
            const float dx = instance.Position.X - m_cameraPosition.X;
            const float dy = instance.Position.Y - m_cameraPosition.Y;
            const float dz = instance.Position.Z - m_cameraPosition.Z;
            const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
            const uint32_t lod = VegetationScatter::SelectLodLevel(
                distance, spec.LodNear, spec.LodFar);
            VegetationInstance updated = instance;
            updated.LodAlpha = m_config.LodCrossfadeEnabled
                ? VegetationScatter::ComputeLodAlpha(distance, spec.LodNear, spec.LodFar)
                : 1.0f;
            grouped.emplace_back(GroupKey{ instance.SpeciesIndex, lod }, updated);
        }
    }
    std::sort(grouped.begin(), grouped.end(),
        [](const auto& a, const auto& b) { return a.first < b.first; });

    std::size_t cursor = 0;
    while (cursor < grouped.size())
    {
        const GroupKey key = grouped[cursor].first;
        std::size_t end = cursor + 1;
        while (end < grouped.size() && grouped[end].first == key) ++end;
        VegetationBatch batch{};
        batch.Key = { m_species[key.SpeciesIndex].Geometry,
            m_species[key.SpeciesIndex].Material,
            m_species[key.SpeciesIndex].InstanceType };
        batch.LodLevel = key.LodLevel;
        batch.Offset = static_cast<uint32_t>(m_orderedInstances.size());
        for (std::size_t i = cursor; i < end; ++i)
        {
            const VegetationInstance& instance = grouped[i].second;
            const VegetationSpecies& spec = m_species[key.SpeciesIndex];
            m_orderedInstances.push_back(instance);
            const float windStrength = m_config.WindEnabled ? spec.WindStrength : 0.0f;
            m_gpuWindData.push_back({ instance.WindPhase, instance.LodAlpha,
                windStrength, instance.Collidable ? 1.0f : 0.0f });
            if (instance.Collidable) ++m_stats.CollidableCount;
            if (instance.Interactable) ++m_stats.InteractableCount;
        }
        batch.Count = static_cast<uint32_t>(m_orderedInstances.size()) - batch.Offset;
        m_batches.push_back(batch);
        cursor = end;
    }
    m_stats.InstanceCount = static_cast<uint32_t>(m_orderedInstances.size());
    m_stats.BatchCount = static_cast<uint32_t>(m_batches.size());
    m_stats.DrawCallCount = std::min(m_stats.BatchCount, m_config.MaxDrawCalls);
}

void VegetationSystem::BuildInstanceSources(
    std::vector<Renderer::InstanceSource>& out,
    Renderer::InstanceCullingConfig* culling) const
{
    out.clear();
    out.reserve(m_orderedInstances.size());
    for (const VegetationInstance& instance : m_orderedInstances)
    {
        const VegetationSpecies& spec = m_species[instance.SpeciesIndex];
        const float c = std::cos(instance.Yaw) * instance.Scale;
        const float s = std::sin(instance.Yaw) * instance.Scale;
        Renderer::InstanceSource source;
        // Row-vector convention: scale -> yaw -> translate.
        source.Model = Math::Matrix4x4(std::array<float, 16>{
            c, 0.0f, -s, 0.0f,
            0.0f, instance.Scale, 0.0f, 0.0f,
            s, 0.0f, c, 0.0f,
            instance.Position.X, instance.Position.Y, instance.Position.Z, 1.0f });
        source.NormalMatrix = Math::Matrix4x4::Identity();
        source.BaseColor = Math::Vector4::One();
        source.Bounds = { instance.Position.X, instance.Position.Y,
            instance.Position.Z, 0.75f * instance.Scale };
        source.Geometry = spec.Geometry;
        source.Material = spec.Material;
        source.Type = spec.InstanceType;
        source.CellId = instance.CellId;
        source.CastShadow = spec.CastShadow;
        out.push_back(source);
    }
    if (culling)
    {
        auto& rule = culling->RuleFor(Renderer::InstanceType::Vegetation);
        rule.MaxDistance = m_config.MaxCullDistance;
        rule.ScreenSizeThreshold = m_config.ScreenSizeThreshold;
        rule.CastShadow = true;
        rule.Enabled = true;
    }
}

std::vector<Math::Vector4> VegetationSystem::BuildGpuWindData() const
{
    return m_gpuWindData;
}

std::vector<VegetationInstance> VegetationSystem::GetCollidableInstances() const
{
    std::vector<VegetationInstance> result;
    if (!m_config.CollisionEnabled) return result;
    for (const auto& instance : m_orderedInstances)
    {
        if (instance.Collidable) result.push_back(instance);
    }
    return result;
}

std::vector<VegetationInstance> VegetationSystem::GetInteractableInstances() const
{
    std::vector<VegetationInstance> result;
    for (const auto& instance : m_orderedInstances)
    {
        if (instance.Interactable) result.push_back(instance);
    }
    return result;
}

} // namespace Aether::World
