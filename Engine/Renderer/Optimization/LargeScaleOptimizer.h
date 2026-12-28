#pragma once

#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/RenderItem.h"

namespace Aether::Renderer
{

class Mesh;

// Stage 11.10: large-scale scene optimization. Combines distance / screen-size
// culling with distance-based mesh LOD selection and mesh/material batching so
// CPU submission and GPU triangle load stay bounded as instance counts grow.
struct LargeScaleConfig
{
    bool Enabled = false;
    bool LodEnabled = true;
    float LodDistance0 = 12.0f;         // distance >= LodDistance0 selects LOD1
    float LodDistance1 = 26.0f;         // distance >= LodDistance1 selects LOD2
    float MaxDistance = 180.0f;
    float ScreenSizeThreshold = 0.0f;   // minimum projected NDC radius
    bool BatchByMesh = true;
};

struct LargeScaleStats
{
    uint32_t InputCount = 0;
    uint32_t VisibleCount = 0;
    uint64_t TrianglesBefore = 0;
    uint64_t TrianglesAfter = 0;
    uint32_t DrawCallsBefore = 0;
    uint32_t DrawCallsAfter = 0;
};

class LargeScaleOptimizer
{
public:
    void RegisterLodChain(
        const Mesh* lod0, const Mesh* lod1, const Mesh* lod2);

    // Transforms the full item list into an optimized submission list.
    // The original item indices are preserved in stats / order when needed.
    void Optimize(
        const Camera& camera,
        const std::vector<RenderItem>& input,
        const LargeScaleConfig& config,
        std::vector<RenderItem>& output,
        std::vector<uint32_t>& outputIndices,
        LargeScaleStats& stats) const;
    void Optimize(
        const Camera& camera,
        const std::vector<RenderItem>& input,
        const LargeScaleConfig& config,
        std::vector<RenderItem>& output,
        std::vector<uint32_t>& outputIndices) const
    {
        LargeScaleStats stats;
        Optimize(camera, input, config, output, outputIndices, stats);
    }

    const LargeScaleStats& GetLastStats() const { return m_lastStats; }

private:
    const Mesh* SelectLod(const Mesh* mesh, float distance,
                          const LargeScaleConfig& config) const;
    static float BoundingRadius(const RenderItem& item);

    std::unordered_map<const Mesh*, std::array<const Mesh*, 3>> m_lodChains;
    mutable LargeScaleStats m_lastStats;
};

} // namespace Aether::Renderer
