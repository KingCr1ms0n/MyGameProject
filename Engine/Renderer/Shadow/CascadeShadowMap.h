#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector4.h"
#include "Renderer/Scene/Camera.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITypes.h"

namespace Aether::RHI
{
class RHICommandList;
class RHIDevice;
class RHIBuffer;
class RHITexture;
}

namespace Aether::Renderer
{

class ShaderCompiler;

// Maximum cascades matching g_CascadeViewProjections / g_CascadeSplits in PBR.hlsl.
static constexpr uint32_t kMaxCascadeCount = 4;

// Configuration of the directional light cascade shadow maps.
// Splits use a practical logarithmic/linear blend controlled by SplitLambda:
// 0 = purely logarithmic (near detail), 1 = purely linear (uniform coverage).
struct CascadeShadowMapConfig
{
    uint32_t CascadeCount = 3;
    uint32_t Resolution = 1024;
    float MaxDistance = 48.0f;
    float SplitLambda = 0.6f;
    int32_t DepthBias = 1;
    float SlopeScaledDepthBias = 2.0f;
    float DepthBiasNormalized = 0.0008f;
    float NormalBias = 0.025f;
    float PCFRadius = 1.25f; // in shadow texels
};

// Per-frame cascade matrices and split distances uploaded into FrameConstants.
struct CascadeShadowFrameData
{
    uint32_t Count = 0;
    std::array<Math::Matrix4x4, kMaxCascadeCount> ViewProjections;
    Math::Vector4 Splits = Math::Vector4::Zero();
};

// Owns a D32_FLOAT Texture2DArray with one slice per directional light cascade,
// a depth-only pipeline shared by all cascades, and per-frame/per-cascade
// ShadowConstants buffers. The depth pass is recorded into the frame's command
// list before the main color pass; the array is then transitioned to a pixel
// shader resource for cascade-selected PCF sampling in PBR.hlsl.
class CascadeShadowMap
{
public:
    static constexpr uint32_t kShadowConstantsParameter = 0;
    static constexpr uint32_t kObjectConstantsParameter = 1;

    // Pure math helper: returns split distances for cascades 0..count-1
    // (remaining entries are clamped to farZ). Exposed for unit testing.
    static std::array<float, kMaxCascadeCount> ComputeSplitDistances(
        float nearZ, float farZ, uint32_t cascadeCount, float lambda);

    // Fits one orthographic light frustum per cascade to the camera sub-frustum
    // and snaps its center to light-space texels to reduce shimmering.
    static CascadeShadowFrameData BuildCascades(
        const Camera& camera,
        const Math::Vector4& lightDirection,
        const CascadeShadowMapConfig& config);

    bool Initialize(
        RHI::RHIDevice& device,
        ShaderCompiler& compiler,
        const std::string& shaderFilePath,
        const CascadeShadowMapConfig& config = {});
    void Shutdown();
    bool IsInitialized() const
    {
        return m_depthTexture && m_dsvHeap && m_rootSignature &&
               m_pipeline && m_constantsReady && m_dsvs[0].Valid;
    }

    const CascadeShadowMapConfig& GetConfig() const { return m_config; }
    uint32_t GetCascadeCount() const { return m_config.CascadeCount; }
    uint32_t GetResolution() const { return m_config.Resolution; }
    // Caller must ensure the GPU is idle before changing pipeline or texture
    // resources via this method.
    void SetConfig(const CascadeShadowMapConfig& config);

    // Transitions the whole array to DepthWrite and binds the depth-only PSO.
    void BeginPass(RHI::RHICommandList& commandList);
    // Selects one cascade slice, uploads its view-projection and clears depth.
    void BeginCascade(
        RHI::RHICommandList& commandList,
        uint32_t frameIndex,
        uint32_t cascadeIndex,
        const Math::Matrix4x4& viewProjection);
    // Transitions the whole array to ShaderResource for PBR.hlsl sampling.
    void EndPass(RHI::RHICommandList& commandList);

    RHI::RHIRootSignature& GetRootSignature() const { return *m_rootSignature; }
    RHI::RHIPipelineState& GetPipelineState() const { return *m_pipeline; }
    RHI::RHIBuffer& GetConstantsBuffer(uint32_t frameIndex, uint32_t cascadeIndex) const
    {
        return *m_constants[frameIndex * kMaxCascadeCount + cascadeIndex];
    }
    RHI::RHITexture& GetTexture() const { return *m_depthTexture; }
    RHI::RHIDescriptorHandle GetDepthStencilView(uint32_t cascadeIndex) const
    {
        return cascadeIndex < kMaxCascadeCount ? m_dsvs[cascadeIndex] : RHI::RHIDescriptorHandle{};
    }

private:
    bool InitializeResources(RHI::RHIDevice& device);
    bool CreatePipeline(
        RHI::RHIDevice& device,
        const std::vector<uint8_t>& vertexShader);

    RHI::RHIDevice* m_device = nullptr;
    CascadeShadowMapConfig m_config;
    std::unique_ptr<RHI::RHITexture> m_depthTexture;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_dsvHeap;
    std::unique_ptr<RHI::RHIRootSignature> m_rootSignature;
    std::unique_ptr<RHI::RHIPipelineState> m_pipeline;
    std::vector<uint8_t> m_vertexShader;
    std::vector<std::unique_ptr<RHI::RHIBuffer>> m_constants;
    std::array<RHI::RHIDescriptorHandle, kMaxCascadeCount> m_dsvs{};
    bool m_constantsReady = false;
    bool m_inShaderResourceState = false;
};

} // namespace Aether::Renderer
