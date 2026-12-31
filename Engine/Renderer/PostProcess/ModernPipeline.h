#pragma once

#include <array>
#include <cstring>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector2.h"
#include "Core/Math/Vector4.h"
#include "Renderer/Culling/GpuCulling.h"
#include "Renderer/Graph/RenderGraph.h"
#include "Renderer/Lighting/Light.h"
#include "Renderer/PostProcess/FullscreenPass.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/RenderItem.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "Renderer/Instancing/InstanceTypes.h"
#include "Renderer/Water/WaterRenderer.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIRayTracing.h"
#include "RHI/RHITypes.h"

namespace Aether::Renderer
{

class Renderer;

struct Stage7Config
{
    // Geometry / lighting path
    bool DeferredEnabled = false;
    bool HDREnabled = false;
    // Screen-space ambient occlusion (requires DeferredEnabled)
    bool SSAOEnabled = false;
    float SSAORadius = 0.6f;
    float SSAOStrength = 0.8f;
    float SSAOBias = 0.02f;
    // Bloom
    bool BloomEnabled = false;
    float BloomThreshold = 1.0f;
    float BloomIntensity = 0.35f;
    float BloomScale = 0.5f;
    // Tone mapping + color grading
    bool ToneMappingEnabled = false;
    uint32_t ToneMappingMode = 1; // 0 = Reinhard, 1 = ACES
    float Exposure = 1.0f;
    // EV stops applied as a second multiplicative exposure factor in PostFinal;
    // 0.0 preserves the original exposure exactly.
    float ExposureCompensation = 0.0f;
    bool ColorGradingEnabled = false;
    float Contrast = 1.0f;
    float Saturation = 1.0f;
    float Temperature = 0.0f;
    float Tint = 0.0f;
    float Vignette = 0.0f;
    // Narkowicz ACES produces linear display values; encode to sRGB by default.
    float Gamma = 2.2f;
    // Temporal anti-aliasing
    bool TAAEnabled = false;
    float TAABlend = 0.9f;
    // Stage 11: atmospheric scattering + volumetric height fog
    bool AtmosphereEnabled = false;
    bool VolumetricFogEnabled = false;
    float FogDensity = 0.006f;
    float FogStart = 0.0f;
    float FogHeightFalloff = 0.03f;
    float FogBaseHeight = 0.0f;
    float FogAnisotropy = 0.72f;
    float FogMaxDistance = 280.0f;
    // Scales volumetric/analytic in-scatter energy independently of fog
    // extinction; 1.0 preserves the Stage 11 cinematic golden baselines.
    float FogInScatterScale = 1.0f;
    // Linear tint applied to fog in-scattering; white preserves baselines.
    Math::Vector4 FogColor{ 1.0f, 1.0f, 1.0f, 1.0f };
    float RayleighScale = 1.0f;
    float MieScale = 1.0f;
    uint32_t FogStepCount = 16;
    float AerialPerspective = 0.65f;
    float SkyIntensity = 1.0f;
    // Opt-in uniform sky/ground bounce fill added to IBL for shaded vertical
    // surfaces; 0.0 preserves all Stage 11 / Stage 12 golden baselines.
    float AmbientFillStrength = 0.0f;
    // Cinematic split toning (warm highlights, cool shadows, filmic S-curve)
    float HighlightWarmth = 0.0f;
    float ShadowCoolness = 0.0f;
    float FilmicContrast = 0.0f;
    // Stage 11: camera motion blur
    bool MotionBlurEnabled = false;
    float MotionBlurStrength = 0.5f;
    float MotionBlurMaxVelocity = 0.04f;
    // Stage 11: circle-of-confusion depth of field
    bool DepthOfFieldEnabled = false;
    float DOFFocusDistance = 20.0f;
    float DOFFocusRange = 12.0f;
    float DOFMaxBlurRadius = 6.0f;
    float DOFStrength = 0.6f;
    // Stage 11: screen-space solar light shafts (god rays)
    bool SunShaftsEnabled = false;
    float SunShaftsStrength = 0.35f;
    float SunShaftsDensity = 0.9f;
    float SunShaftsDecay = 0.94f;
    // Stage 11: CSM-occluded volumetric light shafts inside height fog
    bool VolumetricShaftsEnabled = false;
    float VolumetricShaftsShadowStrength = 0.9f;
    float VolumetricShaftsBoost = 1.6f;
    // Stage 11: DXR ray traced reflection and shadow (requires DeferredEnabled)
    bool RayTracingEnabled = false;
    bool RayTracedReflection = true;
    float RayTracedReflectionStrength = 0.6f;
    bool RayTracedShadows = false;
    float RayTracedShadowStrength = 0.75f;
    // Stage 11: ray traced one-bounce diffuse global illumination
    bool GlobalIlluminationEnabled = false;
    float GIStrength = 0.6f;
    uint32_t GIRayCount = 2;
    float GIMaxDistance = 24.0f;
    // Stage 11: GPU frustum culling and GPU-driven indirect rendering
    bool GpuCullingEnabled = false;
    bool GpuDrivenRenderingEnabled = false;
    float GpuCullingMaxDistance = 150.0f;
    float GpuCullingScreenSizeThreshold = 0.0f;
    // Stage 12 OW-014: water surface pass (opt-in; off preserves all Stage 11 goldens).
    bool WaterEnabled = false;
    float WaterLevel = 0.0f;
    float WaterReflectionStrength = 0.6f;
    float WaterRefractionStrength = 0.55f;
    float WaterFoamWidth = 1.5f;
    float WaterShallowDepth = 2.5f;
    float WaterTimeSeconds = 0.0f;
    bool WaterFoamEnabled = true;
    bool WaterUnderwaterTint = true;
    // M7-03: opt-in creek flow detail (scrolling ripples, shallow riverbed
    // transparency, bank foam). Off preserves the OW-014 baseline goldens.
    bool WaterFlowEnabled = false;
    // M6-01: 0 = normal PostFinal rendering; 1..10 = debug views
    // (albedo, world normal, roughness, metallic, AO, shadow, depth,
    //  HDR scene, tone-map before/after, fog contribution).
    uint32_t DebugViewMode = 0;
    // M6-02: when TAA is active, PostFinal previously multiplied the white
    // fallback g_Bloom by BloomIntensity, adding a uniform white veil. Stage 11
    // golden images depend on that legacy behaviour, so it stays ON by default
    // and Demo001 opts out explicitly via GameProject.json.
    bool BloomFallbackWhiteVeilEnabled = true;
};

// PostConstants layout shared with PostCommon.hlsl (480 bytes).
struct PostConstants
{
    Math::Matrix4x4 InvViewProjection;
    Math::Matrix4x4 PrevViewProjection;
    Math::Matrix4x4 ViewProjection;
    Math::Matrix4x4 View;
    Math::Vector4 CameraPosition;
    Math::Vector4 Params0;
    Math::Vector4 Params1;
    Math::Vector4 Params2;
    Math::Vector4 Params3;
    Math::Vector4 Params4;
    Math::Vector4 Params5;
    Math::Vector4 Params6;
    Math::Vector4 Params7;
    Math::Vector4 Params8; // x=motionBlurEnabled, y=strength, z=maxVelocity, w=dofStrength
    Math::Vector4 Params9; // x=dofEnabled, y=focusDistance, z=focusRange, w=maxBlurRadius
    Math::Vector4 Params10; // x=sunShaftsEnabled, y=strength, z=density, w=decay
    Math::Vector4 Params11; // x=sunUV.x, y=sunUV.y, z=sunVisibility, w=unused
    Math::Vector4 Params12; // x=bloomFallbackWhiteVeilEnabled, yzw=reserved
};

// M6-01 debug view constants shared with DebugView.hlsl (32 bytes).
struct DebugViewConstants
{
    Math::Vector4 Params0; // x=mode, y=nearZ, z=farZ, w=unused
    Math::Vector4 Params1; // x=atmosphereActive, y=ssaoActive, z=shadowActive, w=unused
};
static_assert(sizeof(DebugViewConstants) == 32, "DebugViewConstants layout mismatch");

// Stage 11 ray tracing constants shared with RayTracing.hlsl (256 bytes).
struct RayTracingConstants
{
    Math::Matrix4x4 InvViewProjection;
    Math::Matrix4x4 ViewProjection;
    Math::Vector4 CameraPosition;
    Math::Vector4 LightDirection;
    Math::Vector4 LightColorIntensity;
    Math::Vector4 AmbientLight;
    Math::Vector4 RTParams;
    Math::Vector4 ScreenSize;
    Math::Vector4 GIParams;    // x=enabled, y=strength, z=rayCount, w=maxDistance
    Math::Vector4 FrameParams; // x=frameIndex, yzw=reserved
};
static_assert(sizeof(RayTracingConstants) == 256, "RayTracingConstants layout mismatch");

// Stage 11 atmosphere constants shared with AtmosphereFog.hlsl (464 bytes).
struct AtmosphereConstants
{
    Math::Vector4 FogParams0;          // density, heightFalloff, baseHeight, anisotropy
    Math::Vector4 FogParams1;          // rayleighScale, mieScale, maxDistance, atmosphereEnabled
    Math::Vector4 FogParams2;          // volumetricEnabled, stepCount, aerialPerspective, skyIntensity
    Math::Vector4 SunColorIntensity;   // rgb = linear sun color, w = intensity
    Math::Vector4 SunDirection;        // xyz = normalized direction toward the sun
    Math::Matrix4x4 CascadeViewProjections[4];
    Math::Vector4 CascadeSplits;
    Math::Vector4 CascadeTexelInfo[4]; // x = worldPerTexel, y = depthRange, z = 1/resolution
    Math::Vector4 ShaftParams;         // x = enabled, y = shadowStrength, z = boost, w = cascadeCount
    Math::Vector4 FogParams3;          // x = fogStart, y = inScatterScale, zw = reserved
    Math::Vector4 FogColor;            // rgb = linear in-scatter tint, a = reserved
};

// Stage 7 modern rendering pipeline: owns HDR/GBuffer/post-processing
// resources, declares every multi-pass dependency through RenderGraph, and
// emits resource barriers automatically. All effects are opt-in; when inactive
// Renderer keeps its exact Stage 4-6 forward path.
class ModernPipeline
{
public:
    bool Initialize(
        RHI::RHIDevice& device,
        RHI::RHIContext& context,
        ShaderCompiler& compiler,
        Renderer& renderer);
    void Shutdown();
    bool IsInitialized() const { return m_initialized; }
    bool IsActive() const;

    const Stage7Config& GetConfig() const { return m_config; }
    void SetConfig(const Stage7Config& config);
    // M7-03: advance water animation without forcing a full config rebuild.
    void SetWaterTimeSeconds(float seconds) noexcept { m_config.WaterTimeSeconds = seconds; }
    bool EnsureSize(
        uint32_t width, uint32_t height, const float clearColor[4] = nullptr);

    // Renders one frame through the modern pipeline. The display RTV is the
    // swapchain back buffer or an explicit offscreen render target.
    void Render(
        RHI::RHICommandList& commandList,
        uint32_t frameIndex,
        RHI::RHIDescriptorHandle displayRTV,
        const Camera& camera,
        const std::vector<RenderItem>& items,
        const float clearColor[4],
        const Math::Vector4& lightDirection,
        const Math::Vector4& lightColor,
        const Math::Vector4& ambientLight,
        const std::vector<Light>& localLights);

    RHI::RHIDescriptorHandle GetDepthDSV() const
    {
        return m_depthDSVHeap ? m_depthDSVHeap->GetCPUHandle(0) : RHI::RHIDescriptorHandle{};
    }
    const RenderGraph& GetRenderGraph() const { return m_graph; }
    RenderGraph& GetRenderGraph() { return m_graph; }
    uint32_t GetWidth() const { return m_width; }
    uint32_t GetHeight() const { return m_height; }
    const Math::Vector2& GetCurrentJitter() const { return m_currentJitter; }
    uint32_t GetFrameIndex() const { return m_frameIndex; }

    // OW-007: DXR acceleration structure cache telemetry.
    struct RayTracingCacheStats
    {
        uint32_t CreateSceneCount = 0;
        uint32_t BlasBuildCount = 0;
        uint32_t BlasReuseCount = 0;
        uint32_t TlasUpdateCount = 0;
    };
    const RayTracingCacheStats& GetRayTracingCacheStats() const noexcept
    {
        return m_rtCacheStats;
    }

    // M7-02: GPU-instanced foliage batches produced by World::VegetationSystem.
    struct FoliageBatchDesc
    {
        const Mesh* Geometry = nullptr;
        const PBRMaterial* Material = nullptr;
        uint32_t InstanceOffset = 0;
        uint32_t InstanceCount = 0;
    };
    bool SubmitInstancedFoliage(
        const std::vector<InstanceBufferData>& instances,
        const std::vector<Math::Vector4>& windData,
        const std::vector<FoliageBatchDesc>& batches,
        float timeSeconds);
    uint32_t GetFoliageInstanceCount() const noexcept { return m_foliageInstanceCount; }
    void UpdateFoliageTime(float timeSeconds) noexcept { m_foliageTimeSeconds = timeSeconds; }

    // OW-014: submit Cell-streamed water surface mesh to the GPU water pass.
    bool SubmitWaterMesh(const WaterSurfaceMesh& mesh);
    WaterRenderer* GetWaterRenderer() noexcept { return m_waterRenderer.get(); }
    const WaterRenderer* GetWaterRenderer() const noexcept { return m_waterRenderer.get(); }
    // Public for integrator / regression tests; only called from Render in
    // normal operation. Transforms no longer force a full BLAS rebuild.
    bool UpdateRayTracingScene(const std::vector<RenderItem>& items);

private:
    enum class PassIndex : uint32_t
    {
        SSAORaw = 0,
        SSAOBlur,
        DeferredLighting,
        RayTracing,
        AtmosphereFog,
        LightShafts,
        BloomBright,
        BloomBlurH,
        BloomBlurV,
        TAAResolve,
        MotionBlur,
        DepthOfField,
        PostFinal,
        DebugView,
        Water,
        Count
    };
    static constexpr uint32_t kPassCount = static_cast<uint32_t>(PassIndex::Count);
    static constexpr uint32_t kSRVHeapCapacity = 16;

    RHI::RHIDescriptorHeap& GetPassSRVHeap(
        uint32_t frameIndex, PassIndex pass) const
    {
        return *m_passSRVHeaps[frameIndex % RHI::RHIContext::kFramesInFlight]
                              [static_cast<uint32_t>(pass)];
    }
    bool InitializePasses();
    void WritePostConstants(
        uint32_t frameIndex, const Camera& jitteredCamera,
        const float clearColor[4]);
    void WriteDebugViewConstants(uint32_t frameIndex, const Camera& camera);
    void WriteAtmosphereConstants(
        uint32_t frameIndex, const Math::Vector4& lightDirection,
        const Math::Vector4& lightColor);
    void DrawGeometry(
        RHI::RHICommandList& commandList,
        uint32_t frameIndex,
        const Camera& jitteredCamera,
        const std::vector<RenderItem>& items,
        const float clearColor[4]);
    void DrawDeferredGeometry(
        RHI::RHICommandList& commandList,
        uint32_t frameIndex,
        const Camera& jitteredCamera,
        const std::vector<RenderItem>& items,
        const std::vector<uint32_t>* itemIndices = nullptr);
    void DrawForwardGeometry(
        RHI::RHICommandList& commandList,
        uint32_t frameIndex,
        const Camera& jitteredCamera,
        const std::vector<RenderItem>& items,
        const float clearColor[4]);
    bool InitializeRayTracing();
    void WriteRayTracingConstants(
        uint32_t frameIndex, const Camera& camera,
        const Math::Vector4& lightDirection,
        const Math::Vector4& lightColor,
        const Math::Vector4& ambientLight);
    void BindAtmosphereFogSRVs(
        uint32_t frameIndex, const RHI::RHITexture& source);
    void BindLightShaftsSRVs(uint32_t frameIndex, const RHI::RHITexture& source);
    void BindDeferredLightingSRVs(uint32_t frameIndex, bool ssaoActive);
    void BindSSAORawSRVs(uint32_t frameIndex);
    void BindSSAOBlurSRVs(uint32_t frameIndex);
    void BindBloomSRVs(uint32_t frameIndex, const RHI::RHITexture& source);
    void BindTAASRVs(uint32_t frameIndex, uint32_t prevHistoryIndex,
                     const RHI::RHITexture& source);
    void BindMotionBlurSRVs(uint32_t frameIndex, const RHI::RHITexture& source);
    void BindDOFSRVs(uint32_t frameIndex, const RHI::RHITexture& source);
    void BindFinalSRVs(uint32_t frameIndex, const RHI::RHITexture& source,
                       const RHI::RHITexture& bloom, float bloomIntensity);
    void BindDebugViewSRVs(uint32_t frameIndex, const RHI::RHITexture& source,
                           const RHI::RHITexture& atmosphere,
                           const RHI::RHITexture& bloom);
    void DrawInstancedFoliage(RHI::RHICommandList& commandList,
                              uint32_t frameIndex,
                              const Camera& jitteredCamera);
    void UpdateJitter(uint32_t width, uint32_t height);

    RHI::RHIDevice* m_device = nullptr;
    RHI::RHIContext* m_context = nullptr;
    ShaderCompiler* m_compiler = nullptr;
    Renderer* m_renderer = nullptr;
    Stage7Config m_config;
    RenderGraph m_graph;

    std::unique_ptr<RHI::RHITexture> m_depth;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_depthDSVHeap;
    std::unique_ptr<RHI::RHITexture> m_hdr;
    std::unique_ptr<RHI::RHITexture> m_atmosphere;
    std::unique_ptr<RHI::RHITexture> m_lightShafts;
    std::array<std::unique_ptr<RHI::RHITexture>, 3> m_gbuffer;
    std::unique_ptr<RHI::RHITexture> m_ssaoRaw;
    std::unique_ptr<RHI::RHITexture> m_ssaoBlur;
    std::unique_ptr<RHI::RHITexture> m_bloomA;
    std::unique_ptr<RHI::RHITexture> m_bloomB;
    std::array<std::unique_ptr<RHI::RHITexture>, 2> m_history;
    std::unique_ptr<RHI::RHITexture> m_motionBlur;
    std::unique_ptr<RHI::RHITexture> m_depthOfField;
    std::unique_ptr<RHI::RHITexture> m_rayTracingOutput;
    std::unique_ptr<RHI::RHITexture> m_water;
    std::unique_ptr<WaterRenderer> m_waterRenderer;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_rtvHeap;

    // M7-02: instanced vegetation GBuffer pipeline and GPU buffers.
    std::unique_ptr<RHI::RHIRootSignature> m_foliageRootSignature;
    std::unique_ptr<RHI::RHIPipelineState> m_foliagePipeline;
    std::unique_ptr<RHI::RHIBuffer> m_foliageInstanceBuffer;
    std::unique_ptr<RHI::RHIBuffer> m_foliageWindBuffer;
    std::unique_ptr<RHI::RHIBuffer> m_foliageParamsBuffer;
    std::array<std::unique_ptr<RHI::RHIBuffer>, 16u> m_foliageBatchOffsetBuffers;
    std::unique_ptr<RHI::RHIDescriptorHeap> m_foliageSRVHeap;
    std::vector<FoliageBatchDesc> m_foliageBatches;
    uint32_t m_foliageInstanceCount = 0;
    uint32_t m_foliageCapacity = 0;
    float m_foliageTimeSeconds = 0.0f;

    // Stage 11 DXR ray tracing state (null when hardware DXR is unavailable).
    std::unique_ptr<RHI::RHIRayTracing> m_rayTracing;
    std::unique_ptr<RHI::RHIRayTracingPipeline> m_rtPipeline;
    std::unique_ptr<RHI::RHIRayTracingScene> m_rtScene;
    std::vector<uint8_t> m_rtLibraryBytecode;
    std::vector<std::unique_ptr<RHI::RHIBuffer>> m_rtConstants;
    std::vector<std::unique_ptr<RHI::RHIBuffer>> m_rtMaterials;
    std::string m_rtSceneSignature;
    std::string m_rtStructureSignature;
    std::vector<RHI::RHIRayTracingInstanceDesc> m_rtLastInstances;
    RayTracingCacheStats m_rtCacheStats;
    bool m_rtTlasDirty = false;

    // Stage 11 GPU culling / GPU-driven indirect rendering state.
    std::unique_ptr<GpuCulling> m_gpuCulling;
    std::vector<uint32_t> m_lastVisibleIndices;

    // Per-frame-in-flight descriptor heaps: with two frames in flight the CPU
    // may record frame N+1 while frame N is still executing, so sharing one
    // shader-visible heap would overwrite SRVs still referenced by frame N.
    std::array<
        std::array<std::unique_ptr<RHI::RHIDescriptorHeap>, kPassCount>,
        RHI::RHIContext::kFramesInFlight> m_passSRVHeaps;
    std::vector<std::unique_ptr<RHI::RHIBuffer>> m_postConstants;
    std::vector<std::unique_ptr<RHI::RHIBuffer>> m_debugViewConstants;
    std::vector<std::unique_ptr<RHI::RHIBuffer>> m_atmosphereConstants;
    std::unique_ptr<RHI::RHIBuffer> m_defaultPBRConstants;
    std::unique_ptr<RHI::RHIRootSignature> m_gbufferRootSignature;
    std::unique_ptr<RHI::RHIPipelineState> m_gbufferPipeline;
    std::vector<uint8_t> m_gbufferVS;
    std::vector<uint8_t> m_gbufferPS;
    std::array<FullscreenPass, kPassCount> m_passes;
    std::unordered_map<const PBRMaterial*,
        std::unique_ptr<RHI::RHIPipelineState>> m_hdrPBRPipelines;
    std::unordered_map<const BasicMaterial*,
        std::unique_ptr<RHI::RHIPipelineState>> m_hdrBasicPipelines;
    std::unique_ptr<RHI::RHIPipelineState> m_hdrSkyboxPipeline;

    uint32_t m_width = 0;
    uint32_t m_height = 0;
    uint32_t m_frameIndex = 0;
    uint32_t m_historyIndex = 0;
    Math::Vector2 m_currentJitter{ 0.0f, 0.0f };
    Math::Vector3 m_lastSunDirection{ 0.0f, 1.0f, 0.0f };
    Math::Matrix4x4 m_prevViewProjection = Math::Matrix4x4::Identity();
    float m_previousBloomIntensity = 0.0f;
    std::array<float, 4> m_clearColor = { 0.0f, 0.0f, 0.0f, 1.0f };
    bool m_hasClearColor = false;
    bool m_initialized = false;
};

} // namespace Aether::Renderer
