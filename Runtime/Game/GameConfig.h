#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>

#include "Scene/Serialization/Json.h"

namespace Aether::Game
{

struct WindowConfig
{
    std::string Title = "AetherEngine Game";
    int32_t Width = 1280;
    int32_t Height = 720;
    bool Resizable = true;
};

struct RenderConfig
{
    bool DeferredEnabled = true;
    bool HDREnabled = true;
    bool PBREnabled = true;
    bool ShadowsEnabled = true;
    bool CascadeShadowsEnabled = true;
    bool PointLightShadowsEnabled = true;
    bool ContactShadowsEnabled = true;
    bool SSAOEnabled = true;
    bool BloomEnabled = true;
    bool TAAEnabled = true;
    bool ToneMappingEnabled = true;
    float Exposure = 0.88f;
    float ExposureCompensation = 0.0f;
    int32_t ToneMappingMode = 1;
    float Contrast = 1.18f;
    float Saturation = 1.18f;
    float Temperature = 0.12f;
    float Gamma = 2.2f;
    // Unified picture scaling: light intensities and shadow strength.
    float AmbientIntensity = 1.0f;
    float AmbientFillStrength = 0.0f;
    float DirectionalLightIntensity = 1.0f;
    float ShadowStrength = 0.65f;
    float BloomThreshold = 1.0f;
    float BloomIntensity = 0.35f;
    // Stage 11: atmospheric scattering, volumetric height fog and split toning
    bool AtmosphereEnabled = false;
    bool VolumetricFogEnabled = false;
    float FogDensity = 0.004f;
    float FogStart = 0.0f;
    float FogHeightFalloff = 0.025f;
    float FogBaseHeight = 0.0f;
    float FogAnisotropy = 0.72f;
    float FogMaxDistance = 280.0f;
    float FogInScatterScale = 1.0f;
    float FogColorR = 1.0f;
    float FogColorG = 1.0f;
    float FogColorB = 1.0f;
    float RayleighScale = 1.0f;
    float MieScale = 1.0f;
    int32_t FogStepCount = 16;
    float AerialPerspective = 0.65f;
    float SkyIntensity = 1.0f;
    float HighlightWarmth = 0.0f;
    float ShadowCoolness = 0.0f;
    float FilmicContrast = 0.0f;
    float SunDirectionX = 0.5000f;
    float SunDirectionY = 0.6634f;
    float SunDirectionZ = -0.5567f;
    // Stage 11: camera motion blur and circle-of-confusion depth of field
    bool MotionBlurEnabled = false;
    float MotionBlurStrength = 0.5f;
    float MotionBlurMaxVelocity = 0.04f;
    bool DepthOfFieldEnabled = false;
    float DOFFocusDistance = 20.0f;
    float DOFFocusRange = 12.0f;
    float DOFMaxBlurRadius = 6.0f;
    float DOFStrength = 0.6f;
    // Stage 11: screen-space solar light shafts
    bool SunShaftsEnabled = false;
    float SunShaftsStrength = 0.35f;
    float SunShaftsDensity = 0.9f;
    float SunShaftsDecay = 0.94f;
    // Stage 11: high-quality cascade shadows (PCSS variable penumbra)
    int32_t CascadeCount = 3;
    int32_t CascadeResolution = 1024;
    float CascadeMaxDistance = 48.0f;
    float PCSSMaxPenumbraTexels = 0.0f;
    // Stage 11: CSM-occluded volumetric light shafts inside height fog
    bool VolumetricShaftsEnabled = false;
    float VolumetricShaftsShadowStrength = 0.9f;
    float VolumetricShaftsBoost = 1.6f;
    bool RayTracingEnabled = false;
    bool RayTracedReflection = true;
    float RayTracedReflectionStrength = 0.6f;
    bool RayTracedShadows = false;
    float RayTracedShadowStrength = 0.75f;
    // Stage 11: ray traced diffuse global illumination
    bool GlobalIlluminationEnabled = false;
    float GIStrength = 0.6f;
    uint32_t GIRayCount = 2;
    float GIMaxDistance = 24.0f;
    // Stage 11: GPU culling / GPU driven / large-scale / streaming / memory
    bool GpuCullingEnabled = false;
    bool GpuDrivenRenderingEnabled = false;
    float GpuCullingMaxDistance = 150.0f;
    float GpuCullingScreenSizeThreshold = 0.0f;
    bool LargeScaleOptimizationEnabled = false;
    bool LargeScaleLodEnabled = true;
    float LargeScaleLodDistance0 = 12.0f;
    float LargeScaleLodDistance1 = 26.0f;
    float LargeScaleMaxDistance = 180.0f;
    bool ResourceStreamingEnabled = false;
    uint32_t StreamingBudgetMB = 64u;
    uint32_t StreamingMaxLoadsPerFrame = 2u;
    uint32_t StreamingMaxEvictionsPerFrame = 2u;
    float StreamingLoadDistance = 160.0f;
    float StreamingUnloadDistance = 240.0f;
    uint32_t StreamingCooldownFrames = 4u;
    bool MemoryOptimizationEnabled = false;
    uint32_t MemoryBudgetMB = 512u;
    uint32_t MemoryExternalPressureMB = 0u;
    bool MemoryUploadBufferPool = true;
    // Stage 12 OW-022: Virtual Texture + VRS (opt-in, both default off)
    bool VirtualTextureEnabled = false;
    bool VrsEnabled = false;
    uint32_t VirtualTexturePageSize = 128u;
    uint32_t VirtualTexturePhysicalPageCount = 48u;
    uint32_t VirtualTextureRootPageCount = 4u;
    uint32_t VirtualTextureMipCount = 6u;
    uint32_t VirtualTextureMaxLoadsPerFrame = 4u;
    uint32_t VirtualTextureMaxEvictionsPerFrame = 8u;
    uint32_t VirtualTextureFeedbackWidth = 64u;
    uint32_t VirtualTextureFeedbackHeight = 64u;
    bool VirtualTextureForceSoftwareFeedback = false;
    // 0 = High (1x1), 1 = Medium (1x2), 2 = Low (2x2)
    uint32_t VrsQuality = 0u;
    // M6-01: 0 = normal rendering; 1..10 = GBuffer/HDR/debug views.
    int32_t DebugViewMode = 0;
    // M6-04: Low / Medium / High / Cinematic quality preset. Applied before
    // explicit JSON fields so individual overrides always win.
    std::string QualityPreset = "High";
    void ApplyQualityPreset(std::string_view preset);
    // M6-02: opt-out of the legacy TAA white fallback bloom veil.
    bool BloomFallbackWhiteVeilEnabled = true;
};

struct PhysicsConfig
{
    float GravityX = 0.0f;
    float GravityY = -9.81f;
    float GravityZ = 0.0f;
    float FixedDeltaTime = 1.0f / 60.0f;
};

// Maps semantic input actions (MoveForward, Interact, ...) to Win32 virtual
// keys or synthetic mouse codes (Mouse0 / Mouse1). Can be authored per game
// project and queried from Lua scripts.
class InputActionMap
{
public:
    static constexpr uint32_t kMouseBase = 0x100;

    static uint32_t KeyFromName(std::string_view name);
    static std::string NameFromKey(uint32_t code);

    void Set(std::string action, std::string key);
    bool Has(std::string_view action) const;
    std::string Get(std::string_view action) const;
    uint32_t KeyCode(std::string_view action) const;

    const std::map<std::string, std::string>& GetAll() const noexcept { return m_bindings; }
    static std::map<std::string, std::string> Defaults();

    void Load(const Scene::Serialization::JsonValue& value);
    Scene::Serialization::JsonValue ToJson() const;

private:
    std::map<std::string, std::string> m_bindings = Defaults();
};

struct GameConfig
{
    WindowConfig Window;
    RenderConfig Render;
    PhysicsConfig Physics;
    InputActionMap Input;
    std::map<std::string, std::string> Properties;

    void Load(const Scene::Serialization::JsonValue& root);
    Scene::Serialization::JsonValue ToJson() const;

    // Parses --width=N, --height=N, --title=... and --exposure=N overrides.
    bool ApplyCommandLineOverrides(std::string_view commandLine);
};

} // namespace Aether::Game
