#include "Renderer/Optimization/LargeScaleOptimizer.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <tuple>

#include "Renderer/Geometry/Mesh.h"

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

std::pair<Math::Vector4, float> WorldBounds(const RenderItem& item)
{
    const Math::Vector4 center = TransformPoint(
        { 0.0f, 0.0f, 0.0f, 1.0f }, item.Model);
    float radius = 0.1f;
    for (int sx = -1; sx <= 1; sx += 2)
    {
        for (int sy = -1; sy <= 1; sy += 2)
        {
            for (int sz = -1; sz <= 1; sz += 2)
            {
                const Math::Vector4 corner = TransformPoint(
                    { sx * 0.6f, sy * 0.6f, sz * 0.6f, 1.0f }, item.Model);
                const float dx = corner.X - center.X;
                const float dy = corner.Y - center.Y;
                const float dz = corner.Z - center.Z;
                radius = std::max(radius, std::sqrt(dx * dx + dy * dy + dz * dz));
            }
        }
    }
    return { center, radius };
}

} // namespace

void LargeScaleOptimizer::RegisterLodChain(
    const Mesh* lod0, const Mesh* lod1, const Mesh* lod2)
{
    if (lod0 && lod1 && lod2)
    {
        m_lodChains[lod0] = { lod0, lod1, lod2 };
    }
}

float LargeScaleOptimizer::BoundingRadius(const RenderItem& item)
{
    return WorldBounds(item).second;
}

const Mesh* LargeScaleOptimizer::SelectLod(
    const Mesh* mesh, float distance, const LargeScaleConfig& config) const
{
    if (!config.LodEnabled || !mesh)
    {
        return mesh;
    }
    const auto it = m_lodChains.find(mesh);
    if (it == m_lodChains.end())
    {
        return mesh;
    }
    if (distance >= config.LodDistance1)
    {
        return it->second[2];
    }
    if (distance >= config.LodDistance0)
    {
        return it->second[1];
    }
    return it->second[0];
}

void LargeScaleOptimizer::Optimize(
    const Camera& camera,
    const std::vector<RenderItem>& input,
    const LargeScaleConfig& config,
    std::vector<RenderItem>& output,
    std::vector<uint32_t>& outputIndices,
    LargeScaleStats& stats) const
{
    output.clear();
    outputIndices.clear();
    stats = LargeScaleStats{};
    stats.InputCount = static_cast<uint32_t>(input.size());

    const Math::Matrix4x4 viewProjection = camera.GetViewProjectionMatrix();
    // For row-vector LH projection, (1,1) is cot(fovY/2); scaling by it makes
    // the screen-space threshold a fraction of NDC half-height.
    const float projectionYScale = camera.GetProjectionMatrix().At(1, 1);
    for (uint32_t i = 0; i < input.size(); ++i)
    {
        const RenderItem& item = input[i];
        if (!item.Mesh)
        {
            continue;
        }
        stats.TrianglesBefore += item.Mesh->GetIndexCount() / 3u;
        ++stats.DrawCallsBefore;

        if (!config.Enabled)
        {
            output.push_back(item);
            outputIndices.push_back(i);
            stats.TrianglesAfter += item.Mesh->GetIndexCount() / 3u;
            ++stats.DrawCallsAfter;
            continue;
        }

        const auto [center, radius] = WorldBounds(item);
        const float dx = center.X - camera.Position.X;
        const float dy = center.Y - camera.Position.Y;
        const float dz = center.Z - camera.Position.Z;
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (distance - radius > config.MaxDistance)
        {
            continue;
        }
        if (config.ScreenSizeThreshold > 0.0f)
        {
            const Math::Vector4 clip = TransformPoint(
                { center.X, center.Y, center.Z, 1.0f }, viewProjection);
            if (clip.W <= 0.0f)
            {
                continue;
            }
            const float ndcRadius =
                radius * projectionYScale / std::max(clip.W, 0.001f);
            if (ndcRadius < config.ScreenSizeThreshold)
            {
                continue;
            }
        }

        RenderItem optimized = item;
        optimized.Mesh = SelectLod(item.Mesh, distance, config);
        output.push_back(optimized);
        outputIndices.push_back(i);
        stats.TrianglesAfter += optimized.Mesh->GetIndexCount() / 3u;
        ++stats.DrawCallsAfter;
    }
    stats.VisibleCount = static_cast<uint32_t>(output.size());

    if (config.Enabled && config.BatchByMesh && output.size() > 1)
    {
        std::vector<uint32_t> order(output.size());
        std::iota(order.begin(), order.end(), 0u);
        std::stable_sort(order.begin(), order.end(),
            [&output](uint32_t a, uint32_t b)
            {
                return std::tie(output[a].Mesh, output[a].PBR, output[a].Material) <
                       std::tie(output[b].Mesh, output[b].PBR, output[b].Material);
            });
        std::vector<RenderItem> sorted;
        std::vector<uint32_t> sortedIndices;
        sorted.reserve(output.size());
        sortedIndices.reserve(output.size());
        for (uint32_t index : order)
        {
            sorted.push_back(output[index]);
            sortedIndices.push_back(outputIndices[index]);
        }
        output = std::move(sorted);
        outputIndices = std::move(sortedIndices);
    }
    m_lastStats = stats;
}

} // namespace Aether::Renderer
