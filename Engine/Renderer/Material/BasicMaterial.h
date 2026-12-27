#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector4.h"
#include "Renderer/Lighting/Light.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITypes.h"

namespace Aether::RHI { class RHIDevice; }

namespace Aether::Renderer
{

class ShaderCompiler;

// Shared frame constants for Basic.hlsl (reads the first 96 bytes) and PBR.hlsl
// (reads all fields including the local light array). Kept in one place so both
// shaders stay in sync; the first 128 bytes are unchanged from Stage 4/5 PBR.
struct FrameConstants
{
    Math::Matrix4x4 ViewProjection;
    Math::Vector4 LightDirection;
    Math::Vector4 CameraPosition;
    Math::Vector4 LightColor;    // rgb radiance * intensity (PBR)
    Math::Vector4 AmbientLight;  // rgb diffuse ambient irradiance (PBR)
    Math::Vector4 LightCounts;   // x = local light count in Lights
    LightData Lights[kMaxLights];
    Math::Vector4 IBLParams;     // x = IBL intensity (0 disables), y = prefilter max mip
    Math::Matrix4x4 ShadowViewProjection;
    Math::Vector4 ShadowParams;  // x = normalized depth bias, y = world normal bias,
                                 // z = shadow texel size, w = PCF radius (<=0 disables)
    // Cascade Shadow Maps (Stage 5). g_CascadeParams.x = active cascade count
    // (0 disables CSM and keeps the single-shadow path above); Splits holds the
    // four linear view-space split distances, CameraForward defines view depth.
    Math::Matrix4x4 CascadeViewProjections[4];
    Math::Vector4 CascadeSplits;
    Math::Vector4 CascadeParams; // x = count, y = normalized depth bias,
                                 // z = world normal bias, w = PCF radius
    Math::Vector4 CameraForward;
    Math::Vector4 CascadeBlend;  // x = blend fraction (0 disables),
                                 // y/z/w = blend half-widths for splits 0/1/2
    // Per-cascade world footprint for scale-aware shadow bias:
    // x = world units per shadow texel, y = orthographic depth range.
    Math::Vector4 CascadeTexelInfo[4];
    Math::Vector4 CascadeBiasParams; // x = normal offset (texels),
                                     // y = depth bias (texels)
    // Point Light Shadow cube maps (Stage 5). PointShadowParams:
    // x = active shadow light count (0 disables), y = normalized depth bias,
    // z = world normal bias, w = PCF step in UV space (PCFRadius / resolution).
    Math::Vector4 PointShadowParams;
    Math::Vector4 PointShadowLightIndices[2]; // x = index into Lights
    Math::Vector4 PointShadowFarPlanes[2];    // x = perspective far plane
    Math::Matrix4x4 PointShadowViewProjections[12]; // slot * 6 + cube face
    // Screen-space contact shadows (Stage 5). ContactShadowParams:
    // x = enabled (0/1), y = max ray distance, z = depth bias, w = strength.
    // ContactShadowViewport: x = width, y = height, z = ray step count.
    Math::Matrix4x4 ContactInvProjection;
    Math::Matrix4x4 ContactProjection;
    Math::Matrix4x4 ContactView;
    Math::Vector4 ContactShadowParams;
    Math::Vector4 ContactShadowViewport;
};
static_assert(sizeof(FrameConstants) == 2224, "FrameConstants layout mismatch");

struct ObjectConstants
{
    Math::Matrix4x4 Model;
    Math::Matrix4x4 NormalMatrix;
    Math::Vector4 BaseColor;
};
static_assert(sizeof(ObjectConstants) == 144, "ObjectConstants layout mismatch");

struct BasicMaterialDesc
{
    RHI::RHIFormat ColorTargetFormat = RHI::RHIFormat::R8G8B8A8_UNORM;
    RHI::RHIFormat DepthStencilFormat = RHI::RHIFormat::D32_FLOAT;
    RHI::RHICullMode CullMode = RHI::RHICullMode::Back;
    bool DepthTestEnabled = true;
    bool DepthWriteEnabled = true;
    bool AlphaBlendEnabled = false;
};

class BasicMaterial
{
public:
    static constexpr uint32_t kFrameConstantsParameter = 0;
    static constexpr uint32_t kObjectConstantsParameter = 1;

    bool Initialize(
        RHI::RHIDevice& device,
        ShaderCompiler& compiler,
        const std::string& shaderFilePath,
        const BasicMaterialDesc& desc);
    void Shutdown();
    bool IsInitialized() const { return m_rootSignature != nullptr && m_pipeline != nullptr; }

    RHI::RHIRootSignature& GetRootSignature() const { return *m_rootSignature; }
    RHI::RHIPipelineState& GetPipelineState() const { return *m_pipeline; }
    // Creates a PSO with the same shaders/root signature bound to a different
    // color target format (used by the Stage 7 HDR forward path).
    std::unique_ptr<RHI::RHIPipelineState> CreatePipelineForFormat(
        RHI::RHIDevice& device, RHI::RHIFormat colorFormat,
        RHI::RHIFormat depthFormat) const;

private:
    std::unique_ptr<RHI::RHIRootSignature> m_rootSignature;
    std::unique_ptr<RHI::RHIPipelineState> m_pipeline;
    std::vector<uint8_t> m_vertexShader;
    std::vector<uint8_t> m_pixelShader;
};

} // namespace Aether::Renderer
