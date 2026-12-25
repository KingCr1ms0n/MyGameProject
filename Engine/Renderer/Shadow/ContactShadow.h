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

// Screen-space contact shadow parameters. A depth-only prepass renders the
// visible scene into a viewport-sized D32_FLOAT buffer; PBR.hlsl then marches
// short view-space rays toward the directional light in screen space, darkening
// tight contact regions (object feet, creases) that shadow maps miss.
struct ContactShadowConfig
{
    float MaxRayDistance = 0.55f;  // world-space ray length
    float DepthBias = 0.015f;      // view-space depth tolerance for occlusion
    float Strength = 0.75f;        // maximum darkening [0, 1]
    uint32_t SampleCount = 8;      // ray steps [4, 16]
};

// Owns the viewport-sized depth buffer and depth-only pipeline for the
// screen-space contact shadow prepass. The texture is transitioned to
// ShaderResource after the pass so PBR.hlsl can sample it with Load().
class ContactShadow
{
public:
    static constexpr uint32_t kShadowConstantsParameter = 0;
    static constexpr uint32_t kObjectConstantsParameter = 1;

    bool Initialize(
        RHI::RHIDevice& device,
        ShaderCompiler& compiler,
        const std::string& shadowShaderFilePath,
        const ContactShadowConfig& config = {});
    void Shutdown();
    bool IsInitialized() const
    {
        return m_rootSignature && m_pipeline && m_constantsReady;
    }
    bool HasDepthBuffer() const
    {
        return IsInitialized() && m_depthTexture && m_dsv.Valid &&
               m_width > 0 && m_height > 0;
    }

    const ContactShadowConfig& GetConfig() const { return m_config; }
    void SetConfig(const ContactShadowConfig& config);

    // Reallocates the depth buffer when the render resolution changes.
    // Caller must ensure the GPU is idle before resizing.
    bool EnsureSize(uint32_t width, uint32_t height);
    uint32_t GetWidth() const { return m_width; }
    uint32_t GetHeight() const { return m_height; }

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
    bool CreateDepthResources(uint32_t width, uint32_t height);
    bool CreatePipeline(
        RHI::RHIDevice& device,
        const std::vector<uint8_t>& vertexShader);

    RHI::RHIDevice* m_device = nullptr;
    ContactShadowConfig m_config;
    std::unique_ptr<RHI::RHITexture> m_depthTexture;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_dsvHeap;
    std::unique_ptr<RHI::RHIRootSignature> m_rootSignature;
    std::unique_ptr<RHI::RHIPipelineState> m_pipeline;
    std::vector<uint8_t> m_vertexShader;
    std::vector<std::unique_ptr<RHI::RHIBuffer>> m_constants;
    RHI::RHIDescriptorHandle m_dsv;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    bool m_constantsReady = false;
    bool m_inShaderResourceState = false;
};

} // namespace Aether::Renderer
