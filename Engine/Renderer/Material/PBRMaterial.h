#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Core/Math/Vector4.h"
#include "Renderer/Texture/Texture2D.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITypes.h"

namespace Aether::RHI { class RHIBuffer; class RHIDevice; }

namespace Aether::Renderer
{

class ShaderCompiler;

// Must match the cbuffer layout in PBR.hlsl (b2).
struct PBRMaterialConstants
{
    Math::Vector4 BaseColorFactor;
    Math::Vector4 Params;        // x=Metallic, y=Roughness, z=AO, w=EmissiveIntensity
    Math::Vector4 EmissiveColor; // rgb emissive, linear
    Math::Vector4 NormalParams;  // x=NormalStrength, y=HasNormalMap, z=unused, w=HasBaseColorMap
    Math::Vector4 TextureFlags;  // x=HasMetallicRoughness, y=HasOcclusion, z=HasEmissive, w=CombinedORM
    Math::Vector4 UVTransform;   // xy=translation, zw=scaling (Assimp aiUVTransform)
    Math::Vector4 AlphaParams;   // x=AlphaCutoff, y=AlphaMode(0/1/2), z=UVRotation, w=OcclusionStrength
};
static_assert(sizeof(PBRMaterialConstants) == 112, "PBRMaterialConstants layout mismatch");

// Linear-space metallic-roughness parameters. NormalStrength scales the XY
// component of tangent-space normal maps (1 = untouched, 0 = flat).
struct PBRMaterialParams
{
    Math::Vector4 BaseColor = Math::Vector4::One();
    float Metallic = 0.0f;
    float Roughness = 0.5f;
    float AmbientOcclusion = 1.0f;
    float EmissiveIntensity = 0.0f;
    float NormalStrength = 1.0f;
    Math::Vector4 EmissiveColor = Math::Vector4::Zero();
};

struct PBRMaterialDesc
{
    RHI::RHIFormat ColorTargetFormat = RHI::RHIFormat::R8G8B8A8_UNORM;
    RHI::RHIFormat DepthStencilFormat = RHI::RHIFormat::D32_FLOAT;
    RHI::RHICullMode CullMode = RHI::RHICullMode::Back;
    bool DepthTestEnabled = true;
    bool DepthWriteEnabled = true;
    bool AlphaBlendEnabled = false;
    // Optional tangent-space normal map. When null, a 1x1 flat normal texture
    // is bound and normal perturbation is disabled in the shader.
    const Texture2D* NormalTexture = nullptr;
    // Optional glTF baseColor (albedo) map multiplied with BaseColorFactor.
    const Texture2D* BaseColorTexture = nullptr;
    // glTF metallicRoughnessTexture: G=Roughness, B=Metallic (linear).
    const Texture2D* MetallicRoughnessTexture = nullptr;
    // glTF occlusionTexture: R=AO (linear); when CombinedORM is true AO is
    // read from R of MetallicRoughnessTexture instead.
    const Texture2D* OcclusionTexture = nullptr;
    // glTF emissiveTexture: RGB emissive (sRGB decoded to linear).
    const Texture2D* EmissiveTexture = nullptr;
    bool CombinedORM = false;
    float OcclusionStrength = 1.0f;
    float NormalScale = 1.0f;
    uint32_t AlphaMode = 0; // 0=Opaque, 1=Mask, 2=Blend
    float AlphaCutoff = 0.5f;
    Math::Vector4 UVTransform = { 0.0f, 0.0f, 1.0f, 1.0f };
    float UVRotation = 0.0f;
};

// A PBR material instance owns its root signature, pipeline state, constant
// buffer and optional externally-managed texture maps. When a map is absent,
// Renderer binds its shared flat fallback texture instead.
class PBRMaterial
{
public:
    static constexpr uint32_t kFrameConstantsParameter = 0;
    static constexpr uint32_t kObjectConstantsParameter = 1;
    static constexpr uint32_t kMaterialConstantsParameter = 2;
    static constexpr uint32_t kNormalTextureParameter = 3;     // t0 descriptor table
    static constexpr uint32_t kIrradianceTextureParameter = 4; // t1 descriptor table
    static constexpr uint32_t kPrefilteredTextureParameter = 5; // t2 descriptor table
    static constexpr uint32_t kBRDFLUTParameter = 6;            // t3 descriptor table
    static constexpr uint32_t kShadowTextureParameter = 7;      // t4 descriptor table
    static constexpr uint32_t kCascadeShadowTextureParameter = 8; // t5 descriptor table
    static constexpr uint32_t kPointShadowTextureParameter = 9;   // t6 descriptor table
    static constexpr uint32_t kContactShadowTextureParameter = 10; // t7 descriptor table
    static constexpr uint32_t kBaseColorTextureParameter = 11;     // t8 descriptor table
    static constexpr uint32_t kMetallicRoughnessTextureParameter = 12; // t9 descriptor table
    static constexpr uint32_t kOcclusionTextureParameter = 13;        // t10 descriptor table
    static constexpr uint32_t kEmissiveTextureParameter = 14;         // t11 descriptor table
    static constexpr uint32_t kMaterialTextureCount = 12;             // t0..t11

    bool Initialize(
        RHI::RHIDevice& device,
        ShaderCompiler& compiler,
        const std::string& shaderFilePath,
        const PBRMaterialDesc& desc,
        const PBRMaterialParams& params = {});
    void Shutdown();
    bool IsInitialized() const
    {
        return m_rootSignature != nullptr && m_pipeline != nullptr &&
               m_constantBuffer != nullptr;
    }
    bool HasNormalMap() const { return m_normalTexture != nullptr; }
    const Texture2D* GetNormalTexture() const { return m_normalTexture; }
    bool HasBaseColorMap() const { return m_baseColorTexture != nullptr; }
    const Texture2D* GetBaseColorTexture() const { return m_baseColorTexture; }
    bool HasMetallicRoughnessMap() const { return m_metallicRoughnessTexture != nullptr; }
    const Texture2D* GetMetallicRoughnessTexture() const { return m_metallicRoughnessTexture; }
    bool HasOcclusionMap() const { return m_occlusionTexture != nullptr; }
    const Texture2D* GetOcclusionTexture() const { return m_occlusionTexture; }
    bool HasEmissiveMap() const { return m_emissiveTexture != nullptr; }
    const Texture2D* GetEmissiveTexture() const { return m_emissiveTexture; }
    bool UsesCombinedORM() const { return m_desc.CombinedORM; }
    // Swaps the bound albedo map at runtime (used by resource streaming).
    // The caller must ensure the GPU is idle with respect to this material.
    bool SetBaseColorTexture(const Texture2D* texture);

    // Updates the material constant buffer. The caller must ensure the GPU is
    // idle with respect to this material (e.g. during initialization or after
    // WaitForGPU); per-frame parameter animation will use per-frame upload buffers.
    bool SetParameters(const PBRMaterialParams& params);
    const PBRMaterialParams& GetParameters() const { return m_params; }

    RHI::RHIRootSignature& GetRootSignature() const { return *m_rootSignature; }
    RHI::RHIPipelineState& GetPipelineState() const { return *m_pipeline; }
    RHI::RHIBuffer& GetMaterialConstantsBuffer() const { return *m_constantBuffer; }
    // Creates a PSO with the same shaders/root signature bound to a different
    // color target format (used by the Stage 7 HDR forward path).
    std::unique_ptr<RHI::RHIPipelineState> CreatePipelineForFormat(
        RHI::RHIDevice& device, RHI::RHIFormat colorFormat,
        RHI::RHIFormat depthFormat) const;
    RHI::RHIDescriptorHeap& GetNormalSRVHeap() const { return m_normalTexture->GetSRVHeap(); }
    RHI::RHIDescriptorHeap& GetBaseColorSRVHeap() const { return m_baseColorTexture->GetSRVHeap(); }

private:
    std::unique_ptr<RHI::RHIRootSignature> m_rootSignature;
    std::unique_ptr<RHI::RHIPipelineState> m_pipeline;
    std::unique_ptr<RHI::RHIBuffer> m_constantBuffer;
    const Texture2D* m_normalTexture = nullptr;
    const Texture2D* m_baseColorTexture = nullptr;
    const Texture2D* m_metallicRoughnessTexture = nullptr;
    const Texture2D* m_occlusionTexture = nullptr;
    const Texture2D* m_emissiveTexture = nullptr;
    bool m_hasNormalMap = false;
    std::vector<uint8_t> m_vertexShader;
    std::vector<uint8_t> m_pixelShader;
    PBRMaterialParams m_params;
    PBRMaterialDesc m_desc;
};

} // namespace Aether::Renderer
