#pragma once

#include <cstdint>
#include <vector>

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector4.h"
#include "Renderer/Instancing/InstanceTypes.h"
#include "Renderer/Scene/RenderItem.h"

namespace Aether::Renderer
{

struct InstanceBatchLimits
{
    uint32_t MaxGroups = 64u;
    uint32_t MaxInstancesPerGroup = 256u;
};

// Optional CPU-side culling context for the generic instancing path.
// When ViewProjection is null, screen-size culling is skipped.
struct InstanceCullContext
{
    Math::Vector4 CameraPosition{ 0.0f, 0.0f, 0.0f, 1.0f };
    const Math::Matrix4x4* ViewProjection = nullptr;
    float MaxDistance = 0.0f;            // <= 0 means no additional global override
    float ScreenSizeThreshold = 0.0f;    // <= 0 means no additional global override
    bool EnableDistanceCulling = false;
    bool ShadowPass = false;
};

struct InstanceBatchBuildResult
{
    std::vector<InstanceBatch> Batches;
    std::vector<InstanceSource> Instances; // grouped contiguously by batch
    uint32_t DroppedCount = 0;
    uint64_t CpuBytes = 0;
};

class InstanceBatchBuilder
{
public:
    // Generic path: groups by (mesh, material, type), applies per-type rules,
    // and emits contiguous batches suitable for structured-buffer SRV slicing.
    static InstanceBatchBuildResult Build(
        const std::vector<InstanceSource>& sources,
        const InstanceCullingConfig& config = {},
        const InstanceBatchLimits& limits = {},
        const InstanceCullContext& context = {});

    // Converts contiguous batch instances into the 176-byte GPU buffer layout.
    static std::vector<InstanceBufferData> BuildInstanceData(
        const InstanceBatchBuildResult& result);

    // Legacy-compatible path used by Stage 11 GpuCulling: preserves exact
    // group creation order, first-occurrence offsets and item ordering so the
    // gpuculling / gpudriven golden images stay pixel-identical.
    static std::vector<InstanceBatch> BuildFromRenderItems(
        const std::vector<RenderItem>& items,
        uint32_t maxGroups = 64u,
        uint32_t maxInstancesPerGroup = 256u);

    static std::vector<InstanceBufferData> BuildInstanceDataFromRenderItems(
        const std::vector<RenderItem>& items,
        const std::vector<InstanceBatch>& batches);

    // Generates 20-byte indirect draw commands for the given batches using a
    // caller-provided visible-instance count (GPU culling or CPU culling).
    static std::vector<IndirectDrawCommand> GenerateIndirectCommands(
        const std::vector<InstanceBatch>& batches,
        const std::vector<uint32_t>& visibleCounts,
        uint32_t maxInstancesPerGroup = 256u);
};

} // namespace Aether::Renderer
