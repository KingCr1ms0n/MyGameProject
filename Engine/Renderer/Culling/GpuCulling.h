#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector4.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/RenderItem.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIDescriptor.h"

namespace Aether::Renderer
{

class PBRMaterial;

// Stage 11.8 / 11.9: GPU frustum/distance culling and GPU-driven indirect
// GBuffer rendering. Enabled opt-in through Stage7Config.
struct GpuCullingConfig
{
    bool Enabled = false;
    bool DrivenRendering = false;
    float MaxDistance = 150.0f;
    float ScreenSizeThreshold = 0.0f;
};

// Matches GpuCulling.hlsl / GpuDriven.hlsl GpuInstanceData (176 bytes).
struct GpuCullingInstanceData
{
    Math::Matrix4x4 World;
    Math::Matrix4x4 NormalMatrix;
    Math::Vector4 BaseColor;
    Math::Vector4 Bounds; // xyz = world center, w = bounding radius
    uint32_t GroupIndex = 0;
    uint32_t IndexCount = 0;
    uint32_t FirstIndex = 0;
    uint32_t VertexCount = 0;
};
static_assert(sizeof(GpuCullingInstanceData) == 176,
    "GpuCullingInstanceData layout mismatch");

// Matches CullingConstants in GpuCulling.hlsl (208 bytes).
struct GpuCullingConstants
{
    Math::Matrix4x4 ViewProjection;
    Math::Vector4 CameraPosition;
    Math::Vector4 FrustumPlanes[6];
    Math::Vector4 Params;   // x=maxDistance, y=screenSize, z=count, w=enabled
    Math::Vector4 Viewport; // x=width, y=height
};
static_assert(sizeof(GpuCullingConstants) == 208,
    "GpuCullingConstants layout mismatch");

struct GpuDrivenConstants
{
    Math::Matrix4x4 ViewProjection;
    Math::Vector4 Params;
};
static_assert(sizeof(GpuDrivenConstants) == 80,
    "GpuDrivenConstants layout mismatch");

// Matches GpuDriven.hlsl GpuDrivenMaterialConstants (64 bytes).
struct GpuDrivenMaterialConstants
{
    Math::Vector4 BaseColorFactor;
    Math::Vector4 PBRParams;
    Math::Vector4 EmissiveColor;
    Math::Vector4 NormalParams;
};
static_assert(sizeof(GpuDrivenMaterialConstants) == 64,
    "GpuDrivenMaterialConstants layout mismatch");

class GpuCulling
{
public:
    static constexpr uint32_t kMaxGroups = 64u;
    static constexpr uint32_t kMaxInstancesPerGroup = 256u;

    struct Group
    {
        const Mesh* Geometry = nullptr;
        const PBRMaterial* Material = nullptr;
        uint32_t InstanceOffset = 0;
        uint32_t InstanceCount = 0;
    };

    bool Initialize(
        RHI::RHIDevice& device, RHI::RHIContext& context, ShaderCompiler& compiler);
    void Shutdown();
    bool IsInitialized() const { return m_initialized; }

    // Computes frustum planes and uploads instance data / material constants.
    // Must be called once per frame before Dispatch() and DrawIndirectGBuffer().
    bool BeginFrame(
        const Camera& camera,
        const std::vector<RenderItem>& items,
        const GpuCullingConfig& config,
        uint32_t width,
        uint32_t height);

    // Records the compute culling pass into the frame command list.
    void Dispatch(RHI::RHICommandList& list, uint32_t frameIndex);
    // Restores internal GPU buffer states to Common after frame graph execution.
    void EndFrame(RHI::RHICommandList& list);

    // Executes the GPU-generated indirect GBuffer draws, one per mesh group.
    void DrawIndirectGBuffer(RHI::RHICommandList& list, uint32_t frameIndex);

    // Copies the compact visible index list to a readback buffer at the end of
    // Dispatch(), so the next frame can consume it without stalling the GPU.
    void QueueReadback(RHI::RHICommandList& list);
    // Reads the last completed frame's visible indices (call after WaitForGPU).
    void ReadVisibleIndices(std::vector<uint32_t>& visibleIndices) const;

    uint32_t GetInstanceCount() const { return m_instanceCount; }
    uint32_t GetGroupCount() const { return static_cast<uint32_t>(m_groups.size()); }
    const std::vector<Group>& GetGroups() const { return m_groups; }
    bool WasCullingEnabled() const { return m_lastConfig.Enabled; }

private:
    bool EnsureCapacity(uint32_t instanceCount);
    void BuildFrustumPlanes(const Math::Matrix4x4& viewProjection,
                            Math::Vector4 planes[6]) const;

    RHI::RHIDevice* m_device = nullptr;
    RHI::RHIContext* m_context = nullptr;
    ShaderCompiler* m_compiler = nullptr;

    std::unique_ptr<RHI::RHIRootSignature> m_cullRootSignature;
    std::unique_ptr<RHI::RHIPipelineState> m_cullPipeline;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_cullSRVHeap;

    std::unique_ptr<RHI::RHIRootSignature> m_drivenRootSignature;
    std::unique_ptr<RHI::RHIPipelineState> m_drivenPipeline;
    std::vector<std::unique_ptr<RHI::RHIBuffer>> m_drivenConstants;
    std::vector<std::unique_ptr<RHI::RHIBuffer>> m_materialConstants;
    std::array<std::unique_ptr<RHI::RHIDescriptorHeap>, kMaxGroups> m_drivenSRVHeaps;

    std::vector<std::unique_ptr<RHI::RHIBuffer>> m_cullConstants;
    std::unique_ptr<RHI::RHIBuffer> m_instanceData;
    std::unique_ptr<RHI::RHIBuffer> m_visibleIndices;
    std::unique_ptr<RHI::RHIBuffer> m_visibleCount;
    std::unique_ptr<RHI::RHIBuffer> m_groupIndirectArgs;
    std::unique_ptr<RHI::RHIBuffer> m_groupCounts;
    std::unique_ptr<RHI::RHIBuffer> m_readback;
    std::unique_ptr<RHI::RHIBuffer> m_zeroBuffer;
    uint32_t m_instanceCapacity = 0;
    uint32_t m_instanceCount = 0;
    std::vector<Group> m_groups;
    GpuCullingConfig m_lastConfig;
    RHI::RHIResourceState m_visibleIndicesState = RHI::RHIResourceState::Common;
    RHI::RHIResourceState m_visibleCountState = RHI::RHIResourceState::Common;
    RHI::RHIResourceState m_groupArgsState = RHI::RHIResourceState::Common;
    RHI::RHIResourceState m_groupCountsState = RHI::RHIResourceState::Common;
    bool m_initialized = false;
};

} // namespace Aether::Renderer
