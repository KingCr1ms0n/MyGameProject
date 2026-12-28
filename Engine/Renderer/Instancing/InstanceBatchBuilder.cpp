#include "Renderer/Instancing/InstanceBatchBuilder.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Material/PBRMaterial.h"

namespace Aether::Renderer
{

namespace
{

Math::Vector4 TransformPoint(const Math::Vector4& v, const Math::Matrix4x4& m)
{
    return {
        v.X * m.At(0, 0) + v.Y * m.At(1, 0) + v.Z * m.At(2, 0) + v.W * m.At(3, 0),
        v.X * m.At(0, 1) + v.Y * m.At(1, 1) + v.Z * m.At(2, 1) + v.W * m.At(3, 1),
        v.X * m.At(0, 2) + v.Y * m.At(1, 2) + v.Z * m.At(2, 2) + v.W * m.At(3, 2),
        v.X * m.At(0, 3) + v.Y * m.At(1, 3) + v.Z * m.At(2, 3) + v.W * m.At(3, 3)
    };
}

// Conservative world-space bounding sphere from the transformed unit cube.
// Identical to Stage 11 GpuCulling::BeginFrame so golden images stay stable.
Math::Vector4 ComputeLegacyBounds(const Math::Matrix4x4& model)
{
    const Math::Vector4 center = TransformPoint({ 0.0f, 0.0f, 0.0f, 1.0f }, model);
    float radius = 0.1f;
    for (int sx = -1; sx <= 1; sx += 2)
    {
        for (int sy = -1; sy <= 1; sy += 2)
        {
            for (int sz = -1; sz <= 1; sz += 2)
            {
                const Math::Vector4 corner = TransformPoint(
                    { sx * 0.6f, sy * 0.6f, sz * 0.6f, 1.0f }, model);
                const float dx = corner.X - center.X;
                const float dy = corner.Y - center.Y;
                const float dz = corner.Z - center.Z;
                radius = std::max(radius, std::sqrt(dx * dx + dy * dy + dz * dz));
            }
        }
    }
    return { center.X, center.Y, center.Z, radius };
}

} // namespace

InstanceBatchBuildResult InstanceBatchBuilder::Build(
    const std::vector<InstanceSource>& sources,
    const InstanceCullingConfig& config,
    const InstanceBatchLimits& limits,
    const InstanceCullContext& context)
{
    InstanceBatchBuildResult result;
    std::map<InstanceBatchKey, uint32_t> keyToBatch;
    std::vector<std::vector<InstanceSource>> perGroup;

    for (const InstanceSource& source : sources)
    {
        if (!source.Geometry)
        {
            ++result.DroppedCount;
            continue;
        }
        const InstanceCullingRule& rule = config.RuleFor(source.Type);
        if (!rule.Enabled)
        {
            ++result.DroppedCount;
            continue;
        }
        if (context.ShadowPass && (!rule.CastShadow || !source.CastShadow))
        {
            ++result.DroppedCount;
            continue;
        }
        if (context.EnableDistanceCulling)
        {
            float maxDistance = rule.MaxDistance;
            if (context.MaxDistance > 0.0f)
            {
                maxDistance = std::min(maxDistance, context.MaxDistance);
            }
            const float dx = source.Bounds.X - context.CameraPosition.X;
            const float dy = source.Bounds.Y - context.CameraPosition.Y;
            const float dz = source.Bounds.Z - context.CameraPosition.Z;
            if (std::sqrt(dx * dx + dy * dy + dz * dz) - source.Bounds.W > maxDistance)
            {
                ++result.DroppedCount;
                continue;
            }
        }
        const float screenThreshold =
            std::max(rule.ScreenSizeThreshold, context.ScreenSizeThreshold);
        if (context.ViewProjection && screenThreshold > 0.0f)
        {
            const Math::Vector4 clip = TransformPoint(
                { source.Bounds.X, source.Bounds.Y, source.Bounds.Z, 1.0f },
                *context.ViewProjection);
            const float projectedRadius =
                source.Bounds.W * 2.0f / std::max(clip.W, 0.001f);
            if (projectedRadius < screenThreshold)
            {
                ++result.DroppedCount;
                continue;
            }
        }

        const InstanceBatchKey key{ source.Geometry, source.Material, source.Type };
        const auto it = keyToBatch.find(key);
        uint32_t groupIndex = 0;
        if (it == keyToBatch.end())
        {
            if (result.Batches.size() >= limits.MaxGroups)
            {
                ++result.DroppedCount;
                continue;
            }
            groupIndex = static_cast<uint32_t>(result.Batches.size());
            keyToBatch.emplace(key, groupIndex);
            InstanceBatch batch{};
            batch.Key = key;
            batch.IndexCount = source.Geometry->GetIndexCount();
            batch.FirstIndex = 0;
            result.Batches.push_back(batch);
            perGroup.emplace_back();
        }
        else
        {
            groupIndex = it->second;
            if (perGroup[groupIndex].size() >= limits.MaxInstancesPerGroup)
            {
                ++result.DroppedCount;
                continue;
            }
        }
        perGroup[groupIndex].push_back(source);
    }

    uint32_t offset = 0;
    for (std::size_t g = 0; g < result.Batches.size(); ++g)
    {
        InstanceBatch& batch = result.Batches[g];
        batch.Offset = offset;
        batch.Count = static_cast<uint32_t>(perGroup[g].size());
        offset += batch.Count;
        result.Instances.insert(result.Instances.end(), perGroup[g].begin(), perGroup[g].end());
    }
    result.CpuBytes = static_cast<uint64_t>(result.Batches.size()) * sizeof(InstanceBatch) +
        static_cast<uint64_t>(result.Instances.size()) * sizeof(InstanceSource);
    return result;
}

std::vector<InstanceBufferData> InstanceBatchBuilder::BuildInstanceData(
    const InstanceBatchBuildResult& result)
{
    std::vector<InstanceBufferData> data;
    data.reserve(result.Instances.size());
    for (std::size_t g = 0; g < result.Batches.size(); ++g)
    {
        const InstanceBatch& batch = result.Batches[g];
        for (uint32_t i = batch.Offset; i < batch.Offset + batch.Count; ++i)
        {
            const InstanceSource& source = result.Instances[i];
            InstanceBufferData entry{};
            entry.World = source.Model;
            entry.NormalMatrix = source.NormalMatrix;
            entry.BaseColor = source.BaseColor;
            entry.Bounds = source.Bounds;
            entry.GroupIndex = static_cast<uint32_t>(g);
            entry.IndexCount = source.Geometry->GetIndexCount();
            entry.FirstIndex = 0;
            entry.VertexCount = source.Geometry->GetVertexCount();
            data.push_back(entry);
        }
    }
    return data;
}

std::vector<InstanceBatch> InstanceBatchBuilder::BuildFromRenderItems(
    const std::vector<RenderItem>& items,
    uint32_t maxGroups,
    uint32_t maxInstancesPerGroup)
{
    std::vector<InstanceBatch> batches;
    std::map<std::pair<const Mesh*, const PBRMaterial*>, uint32_t> meshToGroup;
    uint32_t instancesEmitted = 0;
    for (const auto& item : items)
    {
        if (!item.Mesh || !item.Mesh->IsInitialized())
        {
            continue;
        }
        const auto key = std::make_pair(item.Mesh,
            item.PBR && item.PBR->IsInitialized() ? item.PBR : nullptr);
        const auto it = meshToGroup.find(key);
        uint32_t groupIndex = 0;
        if (it == meshToGroup.end())
        {
            if (batches.size() >= maxGroups)
            {
                break;
            }
            groupIndex = static_cast<uint32_t>(batches.size());
            meshToGroup.emplace(key, groupIndex);
            InstanceBatch batch{};
            batch.Key = { key.first, key.second, InstanceType::StaticMesh };
            batch.Offset = instancesEmitted; // first occurrence, legacy semantics
            batch.IndexCount = item.Mesh->GetIndexCount();
            batches.push_back(batch);
        }
        else
        {
            groupIndex = it->second;
        }
        if (batches[groupIndex].Count >= maxInstancesPerGroup)
        {
            continue;
        }
        ++batches[groupIndex].Count;
        ++instancesEmitted;
    }
    return batches;
}

std::vector<InstanceBufferData> InstanceBatchBuilder::BuildInstanceDataFromRenderItems(
    const std::vector<RenderItem>& items,
    const std::vector<InstanceBatch>& batches)
{
    std::vector<InstanceBufferData> data;
    std::map<std::pair<const Mesh*, const PBRMaterial*>, uint32_t> meshToGroup;
    for (const auto& batch : batches)
    {
        meshToGroup.emplace(std::make_pair(batch.Key.Geometry, batch.Key.Material),
            static_cast<uint32_t>(meshToGroup.size()));
    }
    data.reserve(items.size());
    for (const auto& item : items)
    {
        if (!item.Mesh || !item.Mesh->IsInitialized())
        {
            continue;
        }
        const auto key = std::make_pair(item.Mesh,
            item.PBR && item.PBR->IsInitialized() ? item.PBR : nullptr);
        const auto it = meshToGroup.find(key);
        if (it == meshToGroup.end() ||
            data.size() >= static_cast<std::size_t>(batches[it->second].Offset +
                batches[it->second].Count))
        {
            continue;
        }
        InstanceBufferData entry{};
        entry.World = item.Model;
        entry.NormalMatrix = item.NormalMatrix;
        entry.BaseColor = item.BaseColor;
        entry.Bounds = ComputeLegacyBounds(item.Model);
        entry.GroupIndex = it->second;
        entry.IndexCount = item.Mesh->GetIndexCount();
        entry.FirstIndex = 0;
        entry.VertexCount = item.Mesh->GetVertexCount();
        data.push_back(entry);
    }
    return data;
}

std::vector<IndirectDrawCommand> InstanceBatchBuilder::GenerateIndirectCommands(
    const std::vector<InstanceBatch>& batches,
    const std::vector<uint32_t>& visibleCounts,
    uint32_t maxInstancesPerGroup)
{
    std::vector<IndirectDrawCommand> commands;
    commands.reserve(batches.size());
    for (std::size_t g = 0; g < batches.size(); ++g)
    {
        const uint32_t visible = g < visibleCounts.size()
            ? std::min(visibleCounts[g], maxInstancesPerGroup) : 0u;
        IndirectDrawCommand cmd{};
        cmd.IndexCountPerInstance = batches[g].IndexCount;
        cmd.InstanceCount = visible;
        cmd.StartIndexLocation = batches[g].FirstIndex;
        cmd.BaseVertexLocation = 0;
        cmd.StartInstanceLocation = 0;
        commands.push_back(cmd);
    }
    return commands;
}

} // namespace Aether::Renderer
