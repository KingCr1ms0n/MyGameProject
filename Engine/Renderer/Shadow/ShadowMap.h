#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Core/Math/Matrix4x4.h"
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

// Configuration of the directional light shadow map. DepthBias and
// SlopeScaledDepthBias are rasterizer offsets applied during the depth pass;
// DepthBiasNormalized and NormalBias are applied during the lighting lookup.
struct ShadowMapConfig
{
    uint32_t Resolution = 1024;
    int32_t DepthBias = 1;
    float SlopeScaledDepthBias = 2.0f;
    float DepthBiasNormalized = 0.0008f;
    float NormalBias = 0.025f;
    float PCFRadius = 1.25f; // in shadow texels
};

// Must match ShadowConstants (b0) in Shadow.hlsl.
struct ShadowConstants
{
    Math::Matrix4x4 ViewProjection;
};
static_assert(sizeof(ShadowConstants) == 64, "ShadowConstants layout mismatch");

// Owns a single directional-light D32_FLOAT shadow map and its depth-only
// pipeline. The depth pass is recorded into the frame's command list before
// the main color pass; the shadow texture is then transitioned to a pixel
// shader resource for PCF sampling by PBR.hlsl.
class ShadowMap
{
public:
    static constexpr uint32_t kShadowConstantsParameter = 0;
    static constexpr uint32_t kObjectConstantsParameter = 1;

    bool Initialize(
        RHI::RHIDevice& device,
        ShaderCompiler& compiler,
        const std::string& shaderFilePath,
        const ShadowMapConfig& config = {});
    void Shutdown();
    bool IsInitialized() const
    {
        return m_depthTexture && m_dsvHeap && m_rootSignature &&
               m_pipeline && m_constantsReady && m_dsv.Valid;
    }

    const ShadowMapConfig& GetConfig() const { return m_config; }
    uint32_t GetResolution() const { return m_config.Resolution; }
    // Caller must ensure the GPU is idle before changing pipeline bias values.
    void SetConfig(const ShadowMapConfig& config);

    void BeginPass(
        RHI::RHICommandList& commandList,
        uint32_t frameIndex,
        const Math::Matrix4x4& viewProjection);
    void EndPass(RHI::RHICommandList& commandList);

    RHI::RHIRootSignature& GetRootSignature() const { return *m_rootSignature; }
    RHI::RHIPipelineState& GetPipelineState() const { return *m_pipeline; }
    RHI::RHIBuffer& GetConstantsBuffer(uint32_t frameIndex) const
    {
        return *m_constants[frameIndex];
    }
    RHI::RHITexture& GetTexture() const { return *m_depthTexture; }
    RHI::RHIDescriptorHandle GetDepthStencilView() const { return m_dsv; }

private:
    bool InitializeResources(RHI::RHIDevice& device);
    bool CreatePipeline(
        RHI::RHIDevice& device,
        const std::vector<uint8_t>& vertexShader);

    RHI::RHIDevice* m_device = nullptr;
    ShadowMapConfig m_config;
    std::unique_ptr<RHI::RHITexture> m_depthTexture;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_dsvHeap;
    std::unique_ptr<RHI::RHIRootSignature> m_rootSignature;
    std::unique_ptr<RHI::RHIPipelineState> m_pipeline;
    std::vector<uint8_t> m_vertexShader;
    std::vector<std::unique_ptr<RHI::RHIBuffer>> m_constants;
    RHI::RHIDescriptorHandle m_dsv;
    bool m_constantsReady = false;
    bool m_inShaderResourceState = false;
};

} // namespace Aether::Renderer
