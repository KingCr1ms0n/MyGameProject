#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector3.h"
#include "Renderer/Lighting/Light.h"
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

// Number of simultaneous point lights that cast omnidirectional shadows.
// Must match g_PointShadowViewProjections / g_PointShadowLightIndices in PBR.hlsl.
inline constexpr uint32_t kMaxPointShadowLights = 2u;
inline constexpr uint32_t kCubeFaceCount = 6u;

// Configuration of the point light cube shadow maps. Bias fields follow the
// same split between rasterizer offsets (applied on the depth pass) and lookup
// offsets (applied when sampling in PBR.hlsl) as the directional shadow maps.
struct PointLightShadowMapConfig
{
    uint32_t FaceResolution = 512;
    float NearPlane = 0.1f;
    float DefaultRange = 24.0f;  // used when a point light has Range <= 0
    int32_t DepthBias = 1;
    float SlopeScaledDepthBias = 2.0f;
    float DepthBiasNormalized = 0.002f;
    float NormalBias = 0.04f;
    float PCFRadius = 1.25f; // in shadow texels
};

// Orthonormal basis of one DirectX cubemap face (+X, -X, +Y, -Y, +Z, -Z).
// Right/Up match D3D12's cubemap UV convention so a view matrix built from
// them aligns exactly with hardware TextureCubeArray sampling.
struct PointShadowFaceBasis
{
    Math::Vector3 Direction = Math::Vector3::UnitX();
    Math::Vector3 Right = Math::Vector3::UnitZ();
    Math::Vector3 Up = Math::Vector3::UnitY();
};

// Per-frame face matrices and light-to-slot mapping uploaded into FrameConstants.
struct PointLightShadowFrameData
{
    uint32_t Count = 0;
    // Indexed by shadowLightIndex * kCubeFaceCount + faceIndex.
    std::array<Math::Matrix4x4, kMaxPointShadowLights * kCubeFaceCount> ViewProjections;
    // Index into the RenderFrame localLights array for each shadow slot.
    std::array<uint32_t, kMaxPointShadowLights> LightIndices{};
    // Perspective far plane (derived from the light's range) for each slot.
    std::array<float, kMaxPointShadowLights> FarPlanes{};
};

// Owns a D32_FLOAT TextureCubeArray (one 6-face cube per shadow-casting point
// light) and the depth-only pipeline used to render all six faces. The whole
// array is transitioned to a pixel shader resource for hardware-PCF comparison
// sampling by PBR.hlsl after the shadow pass.
class PointLightShadowMap
{
public:
    static constexpr uint32_t kShadowConstantsParameter = 0;
    static constexpr uint32_t kObjectConstantsParameter = 1;
    static constexpr uint32_t kFaceCount = kCubeFaceCount;
    // Total number of 2D array slices in the cube shadow array.
    static constexpr uint32_t kTotalFaces = kMaxPointShadowLights * kCubeFaceCount;

    // Pure math helpers exposed for unit testing.
    static std::array<PointShadowFaceBasis, kCubeFaceCount> GetFaceBases();
    static uint32_t ComputeCubeFace(const Math::Vector3& direction);
    static std::array<Math::Matrix4x4, kCubeFaceCount> BuildFaceViewProjections(
        const Math::Vector3& lightPosition, float nearPlane, float farPlane);
    static PointLightShadowFrameData BuildPointLightShadows(
        const std::vector<Light>& localLights,
        const PointLightShadowMapConfig& config);

    bool Initialize(
        RHI::RHIDevice& device,
        ShaderCompiler& compiler,
        const std::string& shaderFilePath,
        const PointLightShadowMapConfig& config = {});
    void Shutdown();
    bool IsInitialized() const
    {
        return m_depthTexture && m_dsvHeap && m_rootSignature &&
               m_pipeline && m_constantsReady && m_dsvs[0].Valid;
    }

    const PointLightShadowMapConfig& GetConfig() const { return m_config; }
    uint32_t GetFaceResolution() const { return m_config.FaceResolution; }
    // Caller must ensure the GPU is idle before changing pipeline or texture
    // resources via this method.
    void SetConfig(const PointLightShadowMapConfig& config);

    // Transitions the whole array to DepthWrite and binds the depth-only PSO.
    void BeginPass(RHI::RHICommandList& commandList);
    // Selects one cube face, uploads its view-projection and clears its depth.
    void BeginFace(
        RHI::RHICommandList& commandList,
        uint32_t frameIndex,
        uint32_t shadowLightIndex,
        uint32_t faceIndex,
        const Math::Matrix4x4& viewProjection);
    // Transitions the whole array to ShaderResource for PBR.hlsl sampling.
    void EndPass(RHI::RHICommandList& commandList);

    RHI::RHIRootSignature& GetRootSignature() const { return *m_rootSignature; }
    RHI::RHIPipelineState& GetPipelineState() const { return *m_pipeline; }
    RHI::RHITexture& GetTexture() const { return *m_depthTexture; }
    RHI::RHIDescriptorHandle GetDepthStencilView(uint32_t faceIndex) const
    {
        return faceIndex < kTotalFaces ? m_dsvs[faceIndex] : RHI::RHIDescriptorHandle{};
    }

private:
    bool InitializeResources(RHI::RHIDevice& device);
    bool CreatePipeline(
        RHI::RHIDevice& device,
        const std::vector<uint8_t>& vertexShader);

    RHI::RHIDevice* m_device = nullptr;
    PointLightShadowMapConfig m_config;
    std::unique_ptr<RHI::RHITexture> m_depthTexture;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_dsvHeap;
    std::unique_ptr<RHI::RHIRootSignature> m_rootSignature;
    std::unique_ptr<RHI::RHIPipelineState> m_pipeline;
    std::vector<uint8_t> m_vertexShader;
    std::vector<std::unique_ptr<RHI::RHIBuffer>> m_constants;
    std::array<RHI::RHIDescriptorHandle, kTotalFaces> m_dsvs{};
    bool m_constantsReady = false;
    bool m_inShaderResourceState = false;
};

} // namespace Aether::Renderer
