#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector4.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Lighting/Light.h"
#include "Renderer/Material/BasicMaterial.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/Material/SkyboxMaterial.h"
#include "Renderer/Optimization/LargeScaleOptimizer.h"
#include "Renderer/Optimization/MemoryBudgetManager.h"
#include "Renderer/PostProcess/ModernPipeline.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/RenderItem.h"
#include "Renderer/Shadow/CascadeShadowMap.h"
#include "Renderer/Shadow/ContactShadow.h"
#include "Renderer/Shadow/PointLightShadowMap.h"
#include "Renderer/Shadow/ShadowMap.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "Renderer/Texture/BRDFLUT.h"
#include "Renderer/Texture/EnvironmentMap.h"
#include "Renderer/Texture/IBLMap.h"
#include "Renderer/Texture/Texture2D.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "RHI/RHITexture.h"

namespace Aether::Renderer
{

// Forward renderer: owns shader compilation, default material, built-in meshes,
// depth buffer, and per-frame constant buffers. Supports both Stage 4 basic
// materials and Stage 5 PBR materials in the same draw batch.
class Renderer
{
public:
    // OW-024: open world integration scenes contain terrain chunks, vegetation
    // clusters, water, roads, partition markers and characters/NPCs in a single
    // frame, so raise the per-frame draw item ceiling from 32 to 128.
    static constexpr uint32_t kMaxRenderItems = 128;

    bool Initialize(
        RHI::RHIDevice& device,
        RHI::RHIContext& context,
        const std::string& shaderFilePath,
        const std::string& pbrShaderFilePath = AETHER_PBR_SHADER_PATH,
        const std::string& skyboxShaderFilePath = AETHER_SKYBOX_SHADER_PATH,
        const std::string& iblShaderFilePath = AETHER_IBL_SHADER_PATH,
        const std::string& brdfLUTShaderFilePath = AETHER_BRDFLUT_SHADER_PATH,
        const std::string& shadowShaderFilePath = AETHER_SHADOW_SHADER_PATH);
    void Shutdown();
    bool IsInitialized() const { return m_initialized; }
    void WaitForGPU() { if (m_context) m_context->WaitForGPU(); }
    void SetShaderRoot(const std::filesystem::path& root) { m_shaderCompiler.SetShaderRoot(root); }

    // RenderFrame renders into the swapchain back buffer using the renderer's
    // own depth buffer. RenderFrameToTarget renders into an explicit offscreen
    // RTV/DSV pair (used by render tests and screenshot capture).
    void RenderFrame(
        const Camera& camera,
        const std::vector<RenderItem>& items,
        const float clearColor[4],
        const Math::Vector4& lightDirection = { 0.4f, -0.8f, 0.4f, 0.0f },
        const Math::Vector4& lightColor = { 1.0f, 1.0f, 1.0f, 0.0f },
        const Math::Vector4& ambientLight = { 0.06f, 0.06f, 0.06f, 0.0f },
        const std::vector<Light>& localLights = {});

    void RenderFrameToTarget(
        const RenderTargetDesc& target,
        const Camera& camera,
        const std::vector<RenderItem>& items,
        const float clearColor[4],
        const Math::Vector4& lightDirection = { 0.4f, -0.8f, 0.4f, 0.0f },
        const Math::Vector4& lightColor = { 1.0f, 1.0f, 1.0f, 0.0f },
        const Math::Vector4& ambientLight = { 0.06f, 0.06f, 0.06f, 0.0f },
        const std::vector<Light>& localLights = {});

    // Issues draw calls into an already-begun command list whose render target
    // and depth stencil are bound by RHIContext::BeginFrame.
    void Render(
        RHI::RHICommandList& commandList,
        const Camera& camera,
        const std::vector<RenderItem>& items,
        const Math::Vector4& lightDirection = { 0.4f, -0.8f, 0.4f, 0.0f },
        const Math::Vector4& lightColor = { 1.0f, 1.0f, 1.0f, 0.0f },
        const Math::Vector4& ambientLight = { 0.06f, 0.06f, 0.06f, 0.0f },
        const std::vector<Light>& localLights = {},
        const std::function<RHI::RHIPipelineState*(const RenderItem&)>& pipelineOverride = {},
        RHI::RHIPipelineState* skyboxPipelineOverride = nullptr);

    // Optional environment map rendered as the skybox and used to generate
    // split-sum IBL maps. Passing nullptr disables both skybox and IBL, leaving
    // the clear color and legacy ambient term visible.
    bool SetEnvironmentMap(const EnvironmentMap* environmentMap);
    const EnvironmentMap* GetEnvironmentMap() const { return m_environmentMap; }
    void SetIBLIntensity(float intensity) { m_iblIntensity = intensity; }
    float GetIBLIntensity() const { return m_iblIntensity; }
    const IBLMap& GetIBLMap() const { return m_iblMap; }
    void SetUseBRDFLUT(bool enabled) { m_useBRDFLUT = enabled; }
    bool IsUsingBRDFLUT() const { return m_useBRDFLUT; }
    const BRDFLUT& GetBRDFLUT() const { return m_brdfLUT; }
    void SetSkyboxExposure(float exposure) { m_skyboxExposure = exposure; }
    void SetSkyboxTint(const Math::Vector4& tint) { m_skyboxTint = tint; }

    // Directional light shadow mapping is opt-in so existing forward-render
    // pipelines and tests keep their exact pixel output. Enabling it runs a
    // depth-only shadow pass before the main pass in every RenderFrame call.
    void SetShadowsEnabled(bool enabled) { m_shadowsEnabled = enabled; }
    // Gate the directional shadow pass when no directional light in the scene
    // has CastShadow enabled (render config may still request CSM).
    void SetDirectionalLightCastsShadow(bool casts) { m_directionalLightCastsShadow = casts; }
    bool IsDirectionalLightCastsShadow() const { return m_directionalLightCastsShadow; }
    // Explicit PBR material pipeline toggle from RenderConfig::PBREnabled.
    void SetPBREnabled(bool enabled) { m_pbrEnabled = enabled; }
    bool IsPBREnabled() const { return m_pbrEnabled; }
    bool IsShadowsEnabled() const { return m_shadowsEnabled; }
    ShadowMap& GetShadowMap() { return m_shadowMap; }
    const ShadowMap& GetShadowMap() const { return m_shadowMap; }
    void SetShadowConfig(const ShadowMapConfig& config) { m_shadowMap.SetConfig(config); }

    // Cascade Shadow Maps for the directional light (opt-in, mutually exclusive
    // with the single directional shadow map). Splits the camera frustum into
    // up to four cascades so near geometry receives higher shadow resolution.
    void SetCascadeShadowsEnabled(bool enabled) { m_cascadeShadowsEnabled = enabled; }
    bool IsCascadeShadowsEnabled() const { return m_cascadeShadowsEnabled; }
    // Toggles the shader-side cross-fade at cascade splits without changing
    // the light frusta (useful for A/B comparison and diagnostics).
    void SetCascadeBlendingEnabled(bool enabled) { m_cascadeBlendingEnabled = enabled; }
    bool IsCascadeBlendingEnabled() const { return m_cascadeBlendingEnabled; }
    CascadeShadowMap& GetCascadeShadowMap() { return m_cascadeShadowMap; }
    const CascadeShadowMap& GetCascadeShadowMap() const { return m_cascadeShadowMap; }
    void SetCascadeShadowConfig(const CascadeShadowMapConfig& config)
    {
        if (m_context && m_context->IsInitialized())
        {
            m_context->WaitForGPU();
        }
        m_cascadeShadowMap.SetConfig(config);
    }

    // Omnidirectional cube shadow maps for point lights in localLights (opt-in,
    // compatible with both directional shadow paths). Up to
    // kMaxPointShadowLights point lights cast six-face depth maps with PCF.
    void SetPointLightShadowsEnabled(bool enabled) { m_pointLightShadowsEnabled = enabled; }
    bool IsPointLightShadowsEnabled() const { return m_pointLightShadowsEnabled; }
    PointLightShadowMap& GetPointLightShadowMap() { return m_pointLightShadowMap; }
    const PointLightShadowMap& GetPointLightShadowMap() const { return m_pointLightShadowMap; }
    void SetPointLightShadowConfig(const PointLightShadowMapConfig& config)
    {
        if (m_context && m_context->IsInitialized())
        {
            m_context->WaitForGPU();
        }
        m_pointLightShadowMap.SetConfig(config);
    }

    // Screen-space contact shadows from a viewport-sized depth prepass
    // (opt-in, compatible with directional shadow maps / CSM / point shadows).
    void SetContactShadowsEnabled(bool enabled) { m_contactShadowsEnabled = enabled; }
    bool IsContactShadowsEnabled() const { return m_contactShadowsEnabled; }
    ContactShadow& GetContactShadow() { return m_contactShadow; }
    const ContactShadow& GetContactShadow() const { return m_contactShadow; }
    void SetContactShadowConfig(const ContactShadowConfig& config)
    {
        m_contactShadow.SetConfig(config);
    }

    // Stage 7 modern rendering pipeline (opt-in; all effects off by default).
    void SetStage7Config(const Stage7Config& config)
    {
        m_baseStage7Config = config;
        m_stage7Configured = true;
        m_memoryConfigDirty = true;
        if (m_modern) m_modern->SetConfig(config);
    }
    bool HasStage7Config() const noexcept { return m_stage7Configured; }
    const Stage7Config& GetStage7Config() const
    {
        // Before Initialize(), return the last SetStage7Config() value so
        // pre-init configuration round-trips consistently.
        return m_modern ? m_modern->GetConfig() : m_baseStage7Config;
    }
    ModernPipeline& GetModernPipeline() { return *m_modern; }
    const ModernPipeline& GetModernPipeline() const { return *m_modern; }

    // Stage 11.10 large-scale scene optimization (LOD, culling, batching).
    void SetLargeScaleConfig(const LargeScaleConfig& config)
    {
        m_largeScaleConfig = config;
    }
    const LargeScaleConfig& GetLargeScaleConfig() const { return m_largeScaleConfig; }
    void RegisterLodChain(const Mesh* lod0, const Mesh* lod1, const Mesh* lod2)
    {
        m_largeScaleOptimizer.RegisterLodChain(lod0, lod1, lod2);
    }
    const LargeScaleStats& GetLargeScaleStats() const
    {
        return m_largeScaleOptimizer.GetLastStats();
    }

    // Stage 11.12 memory optimization (VRAM budget, upload-buffer pool,
    // budget-driven quality degradation).
    void SetMemoryOptimizationConfig(const MemoryOptimizationConfig& config)
    {
        m_memoryOptimizationConfig = config;
        m_memoryConfigDirty = true;
    }
    const MemoryOptimizationConfig& GetMemoryOptimizationConfig() const
    {
        return m_memoryOptimizationConfig;
    }
    const MemoryOptimizationStats& GetMemoryOptimizationStats() const
    {
        return m_memoryBudget.GetStats();
    }
    bool RegisterMemoryAllocation(const std::string& id, uint64_t bytes)
    {
        return m_memoryBudget.Register(id, bytes);
    }
    bool UnregisterMemoryAllocation(const std::string& id)
    {
        return m_memoryBudget.Unregister(id);
    }
    RHI::RHIDescriptorHandle GetModernDepthStencilView() const;

    BasicMaterial& GetDefaultMaterial() { return m_defaultMaterial; }
    Mesh& GetTriangleMesh() { return m_triangle; }
    Mesh& GetCubeMesh() { return m_cube; }
    Mesh& GetSphereMesh() { return m_sphere; }
    Mesh& GetPlaneMesh() { return m_plane; }
    ShaderCompiler& GetShaderCompiler() { return m_shaderCompiler; }
    const std::string& GetPBRShaderPath() const { return m_pbrShaderFilePath; }
    RHI::RHIDescriptorHandle GetDepthStencilView() const;

private:
    friend class ModernPipeline;
    void DrawSkybox(
        RHI::RHICommandList& commandList, uint32_t frameIndex, const Camera& camera,
        RHI::RHIPipelineState* pipelineOverride = nullptr);
    Math::Matrix4x4 ComputeShadowViewProjection(
        const std::vector<RenderItem>& items,
        const Math::Vector4& lightDirection) const;
    void PrepareShadowPass(
        const Camera& camera,
        const std::vector<RenderItem>& items,
        const Math::Vector4& lightDirection,
        const std::vector<Light>& localLights);
    void RenderShadowPass(
        RHI::RHICommandList& commandList,
        uint32_t frameIndex,
        const Camera& camera,
        const std::vector<RenderItem>& items);
    bool EnsureDepthBuffer(uint32_t width, uint32_t height);
    bool EnsureContactShadowBuffer(uint32_t width, uint32_t height);
    bool EnsureConstantBuffers();
    void WriteFrameConstants(uint32_t frameIndex, const Camera& camera,
                             const Math::Vector4& lightDirection,
                             const Math::Vector4& lightColor,
                             const Math::Vector4& ambientLight,
                             const std::vector<Light>& localLights) const;
    void WriteObjectConstants(uint32_t frameIndex, uint32_t itemIndex,
                              const RenderItem& item) const;
    void ApplyMemoryOptimization();
    static Stage7Config ApplyMemoryDegrade(
        const Stage7Config& base, uint32_t degradeLevel);

    RHI::RHIDevice* m_device = nullptr;
    RHI::RHIContext* m_context = nullptr;
    ShaderCompiler m_shaderCompiler;
    std::string m_pbrShaderFilePath;
    BasicMaterial m_defaultMaterial;
    SkyboxMaterial m_skyboxMaterial;
    const EnvironmentMap* m_environmentMap = nullptr;
    float m_skyboxExposure = 1.0f;
    Math::Vector4 m_skyboxTint = Math::Vector4::One();
    std::vector<std::unique_ptr<RHI::RHIBuffer>> m_skyboxConstantBuffers;
    Mesh m_triangle;
    Mesh m_cube;
    Mesh m_sphere;
    Mesh m_plane;
    std::unique_ptr<RHI::RHIFence> m_uploadFence;
    std::unique_ptr<Texture2D> m_defaultNormalTexture;
    std::unique_ptr<Texture2D> m_whiteTexture;
    IBLMap m_iblMap;
    BRDFLUT m_brdfLUT;
    ShadowMap m_shadowMap;
    CascadeShadowMap m_cascadeShadowMap;
    PointLightShadowMap m_pointLightShadowMap;
    ContactShadow m_contactShadow;
    std::unique_ptr<RHI::RHITexture> m_fallbackCascadeTexture;
    std::unique_ptr<RHI::RHITexture> m_fallbackPointShadowTexture;
    EnvironmentMap m_fallbackEnvironment;
    float m_iblIntensity = 0.0f;
    bool m_useBRDFLUT = true;
    bool m_shadowsEnabled = false;
    bool m_directionalLightCastsShadow = true;
    bool m_pbrEnabled = true;
    bool m_cascadeShadowsEnabled = false;
    bool m_cascadeBlendingEnabled = true;
    bool m_pointLightShadowsEnabled = false;
    bool m_contactShadowsEnabled = false;
    Math::Matrix4x4 m_shadowViewProjection = Math::Matrix4x4::Identity();
    Math::Vector4 m_shadowParams = Math::Vector4::Zero();
    CascadeShadowFrameData m_cascadeFrame;
    PointLightShadowFrameData m_pointShadowFrame;
    std::vector<std::unique_ptr<RHI::RHIDescriptorHeap>> m_pbrTextureHeaps;
    std::unique_ptr<RHI::RHITexture> m_depthTexture;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_depthHeap;
    std::unique_ptr<ModernPipeline> m_modern;
    LargeScaleConfig m_largeScaleConfig;
    LargeScaleOptimizer m_largeScaleOptimizer;
    MemoryOptimizationConfig m_memoryOptimizationConfig;
    MemoryBudgetManager m_memoryBudget;
    Stage7Config m_baseStage7Config;
    bool m_stage7Configured = false;
    bool m_memoryConfigDirty = true;
    RHI::RHIDescriptorHandle m_displayRTV;
    Math::Vector4 m_lastLightDirection = { 0.4f, -0.8f, 0.4f, 0.0f };
    Math::Vector4 m_lastLightColor = { 1.0f, 1.0f, 1.0f, 0.0f };
    Math::Vector4 m_lastAmbientLight = { 0.06f, 0.06f, 0.06f, 0.0f };
    std::vector<Light> m_lastLocalLights;
    std::vector<std::unique_ptr<RHI::RHIBuffer>> m_frameConstantBuffers;
    std::vector<std::unique_ptr<RHI::RHIBuffer>> m_objectConstantBuffers;
    uint32_t m_depthWidth = 0;
    uint32_t m_depthHeight = 0;
    bool m_constantBuffersReady = false;
    bool m_initialized = false;
};

} // namespace Aether::Renderer
