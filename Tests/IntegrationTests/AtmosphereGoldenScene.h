#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <vector>

#include "Core/Math/MathUtils.h"
#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector4.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/PostProcess/ModernPipeline.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Texture/EnvironmentMap.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDevice.h"
#include "RenderProbe.h"

namespace Aether::Test
{

// Fixed Stage 11 reference scene for 11.3 Render Test / golden-image regression.
// Camera, sun, geometry, materials, resolution and warm-up frame count are all
// constant so that repeated captures on the same GPU are pixel-stable, while
// cross-GPU/driver differences are handled by tolerance-based image comparison.
class AtmosphereGoldenScene
{
public:
    static constexpr uint32_t kWidth = 320u;
    static constexpr uint32_t kHeight = 240u;
    static constexpr uint32_t kWarmupFrames = 4u;
    static constexpr const char* kAtmosphereBaselineFileName = "AtmosphereGolden.png";
    static constexpr const char* kShadowBaselineFileName = "ShadowGolden.png";
    static constexpr const char* kRayTracingBaselineFileName = "RayTracingGolden.png";

    enum class CameraPreset
    {
        Atmosphere, // back-lit sun, sky scattering, volumetric fog and light shafts
        Shadow,     // receiver board with visible PCSS / CSM shadow footprints
        RayTracing, // DXR ray traced reflection and ray traced sun shadow
    };

    static const char* BaselineFileName(CameraPreset preset)
    {
        switch (preset)
        {
        case CameraPreset::Shadow: return kShadowBaselineFileName;
        case CameraPreset::RayTracing: return kRayTracingBaselineFileName;
        case CameraPreset::Atmosphere:
        default: return kAtmosphereBaselineFileName;
        }
    }

    // 10:00 AM solar position at 40N equinox (direction toward the sun),
    // consistent with GameProject.json / ManorEstate scene.
    static Math::Vector4 SunDirection()
    {
        return { 0.5000f, 0.6634f, -0.5567f, 0.0f };
    }

    static Math::Vector4 LightDirection()
    {
        const Math::Vector4 sun = SunDirection();
        return { -sun.X, -sun.Y, -sun.Z, 0.0f };
    }

    static Math::Vector4 LightColor()
    {
        return { 2.6f, 2.25f, 1.85f, 0.0f };
    }

    static Math::Vector4 AmbientLight()
    {
        return { 0.05f, 0.06f, 0.08f, 0.0f };
    }

    static const float* ClearColor()
    {
        static constexpr float kClear[4] = { 0.04f, 0.06f, 0.10f, 1.0f };
        return kClear;
    }

    static Renderer::CascadeShadowMapConfig CascadeConfig()
    {
        Renderer::CascadeShadowMapConfig csm;
        csm.CascadeCount = 3;
        csm.Resolution = 512;
        csm.MaxDistance = 48.0f;
        csm.SplitLambda = 0.6f;
        csm.NormalBiasTexels = 1.5f;
        csm.DepthBiasTexels = 2.5f;
        csm.ShadowStrength = 1.0f;
        csm.PCFRadius = 1.25f;
        csm.PCSSMaxPenumbraTexels = 3.5f;
        return csm;
    }

    static Renderer::CascadeShadowMapConfig RayTracingCascadeConfig()
    {
        Renderer::CascadeShadowMapConfig csm = CascadeConfig();
        // Let the ray traced sun shadow provide the direct-light occlusion
        // while CSM still drives cascade-occluded volumetric shafts.
        csm.ShadowStrength = 0.15f;
        return csm;
    }

    static Renderer::Stage7Config GoldenConfig()
    {
        Renderer::Stage7Config config;
        config.DeferredEnabled = true;
        config.HDREnabled = true;
        config.ToneMappingEnabled = true;
        config.ToneMappingMode = 1;
        config.Exposure = 0.62f;
        config.ColorGradingEnabled = true;
        config.Contrast = 1.32f;
        config.Saturation = 1.25f;
        config.Temperature = 0.30f;
        config.Gamma = 2.2f;
        config.TAAEnabled = true;
        config.BloomEnabled = true;
        config.BloomThreshold = 1.0f;
        config.BloomIntensity = 0.35f;
        config.BloomScale = 0.5f;
        config.AtmosphereEnabled = true;
        config.VolumetricFogEnabled = true;
        config.FogDensity = 0.012f;
        config.FogHeightFalloff = 0.03f;
        config.FogBaseHeight = 0.0f;
        config.FogAnisotropy = 0.78f;
        config.FogMaxDistance = 120.0f;
        config.RayleighScale = 1.0f;
        config.MieScale = 1.0f;
        config.FogStepCount = 24;
        config.AerialPerspective = 0.35f;
        config.SkyIntensity = 0.75f;
        config.HighlightWarmth = 0.65f;
        config.ShadowCoolness = 0.40f;
        config.FilmicContrast = 0.55f;
        config.MotionBlurEnabled = true;
        config.MotionBlurStrength = 0.45f;
        config.MotionBlurMaxVelocity = 0.03f;
        config.DepthOfFieldEnabled = true;
        config.DOFFocusDistance = 12.0f;
        config.DOFFocusRange = 8.0f;
        config.DOFMaxBlurRadius = 4.0f;
        config.DOFStrength = 0.5f;
        config.SunShaftsEnabled = true;
        config.SunShaftsStrength = 0.45f;
        config.SunShaftsDensity = 0.9f;
        config.SunShaftsDecay = 0.94f;
        config.VolumetricShaftsEnabled = true;
        config.VolumetricShaftsShadowStrength = 0.9f;
        config.VolumetricShaftsBoost = 2.5f;
        return config;
    }

    // Enables DXR one-bounce reflection and ray traced sun shadow on top of
    // the fixed golden configuration. Falls back cleanly when DXR is absent.
    static Renderer::Stage7Config RayTracingConfig()
    {
        Renderer::Stage7Config config = GoldenConfig();
        config.RayTracingEnabled = true;
        config.RayTracedReflection = true;
        config.RayTracedReflectionStrength = 0.8f;
        config.RayTracedShadows = true;
        config.RayTracedShadowStrength = 0.9f;
        return config;
    }

    bool Initialize()
    {
        if (!m_window.Initialize(L"AetherEngine 11.3 Golden Render Test", kWidth, kHeight))
        {
            return false;
        }
        m_window.Show();
        m_device = RHI::RHICreateDevice(RHI::RHIBackend::D3D12);
        if (!m_device ||
            !m_context.Initialize(*m_device, m_window.GetHandle(), kWidth, kHeight))
        {
            return false;
        }
        if (!m_renderer.Initialize(*m_device, m_context, AETHER_BASIC_SHADER_PATH))
        {
            return false;
        }

        auto uploadFence = m_device->CreateFence();
        Renderer::EnvironmentMap::SkyParams skyParams{};
        skyParams.SunDirection = { SunDirection().X, SunDirection().Y, SunDirection().Z };
        const std::vector<uint16_t> skyPixels =
            Renderer::EnvironmentMap::CreateProceduralSky(128, skyParams);
        if (!uploadFence ||
            !m_sky.Initialize(*m_device, *m_context.GetQueue(), *uploadFence,
                128, skyPixels.data(), skyPixels.size(), "Stage11GoldenSky") ||
            !m_renderer.SetEnvironmentMap(&m_sky))
        {
            return false;
        }

        Renderer::PBRMaterialDesc desc{};
        desc.ColorTargetFormat = RHI::RHIFormat::R8G8B8A8_UNORM;
        desc.DepthStencilFormat = RHI::RHIFormat::D32_FLOAT;
        auto makeMaterial = [this, &desc](Renderer::PBRMaterial& material,
            const Math::Vector4& color, float metallic, float roughness)
        {
            Renderer::PBRMaterialParams params;
            params.BaseColor = color;
            params.Metallic = metallic;
            params.Roughness = roughness;
            return material.Initialize(
                *m_device, m_renderer.GetShaderCompiler(),
                AETHER_PBR_SHADER_PATH, desc, params);
        };
        if (!makeMaterial(m_floorMaterial, { 0.55f, 0.52f, 0.46f, 1.0f }, 0.0f, 0.85f) ||
            !makeMaterial(m_redMaterial, { 0.86f, 0.16f, 0.10f, 1.0f }, 0.0f, 0.45f) ||
            !makeMaterial(m_greenMaterial, { 0.14f, 0.55f, 0.26f, 1.0f }, 0.0f, 0.50f) ||
            !makeMaterial(m_pillarMaterial, { 0.35f, 0.34f, 0.33f, 1.0f }, 0.0f, 0.75f))
        {
            return false;
        }

        m_renderer.SetCascadeShadowsEnabled(true);
        m_renderer.SetCascadeShadowConfig(CascadeConfig());
        m_renderer.SetStage7Config(GoldenConfig());

        using Aether::Math::Matrix4x4;
        Renderer::RenderItem floor;
        // Plane lies in XY facing -Z; the 10:00 AM sun also shines from -Z,
        // so this receiver plane catches clear cascade / PCSS shadows.
        floor.Mesh = &m_renderer.GetPlaneMesh();
        floor.PBR = &m_floorMaterial;
        floor.Model = Matrix4x4::Translation(0.0f, 0.0f, -2.0f) *
                      Matrix4x4::Scaling(30.0f, 30.0f, 1.0f);
        floor.NormalMatrix = floor.Model.NormalMatrix();
        m_items.push_back(floor);

        Renderer::RenderItem sphere;
        sphere.Mesh = &m_renderer.GetSphereMesh();
        sphere.PBR = &m_redMaterial;
        sphere.Model = Matrix4x4::Translation(1.0f, 1.0f, -3.5f);
        sphere.NormalMatrix = sphere.Model.NormalMatrix();
        m_items.push_back(sphere);

        Renderer::RenderItem cube;
        cube.Mesh = &m_renderer.GetCubeMesh();
        cube.PBR = &m_greenMaterial;
        cube.Model = Matrix4x4::Translation(-1.5f, -0.8f, -3.5f) *
                     Matrix4x4::Scaling(1.0f, 1.0f, 1.0f);
        cube.NormalMatrix = cube.Model.NormalMatrix();
        m_items.push_back(cube);

        // Elevated caster in front of the receiver plane produces a wide PCSS
        // penumbra versus fixed 3x3 PCF.
        Renderer::RenderItem caster;
        caster.Mesh = &m_renderer.GetCubeMesh();
        caster.PBR = &m_pillarMaterial;
        caster.Model = Matrix4x4::Translation(2.5f, 2.5f, -3.5f) *
                       Matrix4x4::Scaling(1.2f, 1.2f, 1.2f);
        caster.NormalMatrix = caster.Model.NormalMatrix();
        m_items.push_back(caster);

        // Tall occluder silhouetted toward the low-angle morning sun, producing
        // cascade shadows and CSM-occluded volumetric shafts.
        Renderer::RenderItem pillar;
        pillar.Mesh = &m_renderer.GetCubeMesh();
        pillar.PBR = &m_pillarMaterial;
        pillar.Model = Matrix4x4::Translation(5.0f, 3.0f, -5.0f) *
                       Matrix4x4::Scaling(1.0f, 4.5f, 1.0f);
        pillar.NormalMatrix = pillar.Model.NormalMatrix();
        m_items.push_back(pillar);

        SetCameraPreset(CameraPreset::Atmosphere);

        m_probe = std::make_unique<RenderProbe>(
            *m_device, *m_context.GetQueue(), kWidth, kHeight, ClearColor());
        return m_probe && m_probe->IsValid();
    }

    void SetCameraPreset(CameraPreset preset)
    {
        if (preset == CameraPreset::Shadow)
        {
            m_camera.Position = { 0.0f, 5.0f, -6.5f };
            m_camera.LookAt({ 0.0f, -1.0f, -2.0f });
            m_camera.FovY = Aether::Math::DegreesToRadians(55.0f);
        }
        else if (preset == CameraPreset::RayTracing)
        {
            // Frames the receiver plane, reflective sphere and caster shadows so
            // both ray traced reflection and ray traced sun shadow are visible.
            m_camera.Position = { -1.5f, 4.0f, -7.0f };
            m_camera.LookAt({ 0.3f, -0.3f, -2.5f });
            m_camera.FovY = Aether::Math::DegreesToRadians(60.0f);
        }
        else
        {
            m_camera.Position = { -4.0f, 3.0f, 3.0f };
            m_camera.LookAt({ 2.7f, 4.0f, -3.8f });
            m_camera.FovY = Aether::Math::DegreesToRadians(80.0f);
        }
        m_camera.SetAspect(static_cast<float>(kWidth) / static_cast<float>(kHeight));
    }

    // Runs kWarmupFrames frames to settle TAA / volumetric fog jitter and
    // returns tightly packed RGBA8 pixels of the final frame.
    bool Render(std::vector<uint8_t>& rgbaOut)
    {
        return RenderWithConfig(GoldenConfig(), LightDirection(), rgbaOut);
    }

    bool RenderRayTracing(std::vector<uint8_t>& rgbaOut)
    {
        return RenderWithConfig(RayTracingConfig(), LightDirection(), rgbaOut);
    }

    bool RenderWithConfig(
        const Renderer::Stage7Config& config,
        const Math::Vector4& lightDirection,
        std::vector<uint8_t>& rgbaOut,
        uint32_t warmupFrames = kWarmupFrames)
    {
        if (!m_probe || m_items.empty()) return false;
        m_renderer.SetStage7Config(config);
        // Keep the CSM / ray traced shadow split stable across RT on/off
        // perturbation tests so the diff isolates the ray traced contribution.
        if (config.RayTracingEnabled || config.RayTracedShadows)
        {
            m_renderer.SetCascadeShadowConfig(RayTracingCascadeConfig());
        }
        std::optional<PixelImage> last;
        for (uint32_t frame = 0; frame < warmupFrames; ++frame)
        {
            m_renderer.RenderFrameToTarget(
                m_probe->Target(), m_camera, m_items, ClearColor(),
                lightDirection, LightColor(), AmbientLight());
            last = m_probe->ReadPixels(m_context.GetFrameCount());
        }
        if (!last) return false;
        rgbaOut.resize(static_cast<std::size_t>(kWidth) * kHeight * 4);
        const uint32_t rowBytes = kWidth * 4;
        for (uint32_t y = 0; y < kHeight; ++y)
        {
            for (uint32_t x = 0; x < kWidth; ++x)
            {
                const Pixel p = last->At(x, y);
                uint8_t* dst = rgbaOut.data() + static_cast<std::size_t>(y) * rowBytes + x * 4;
                dst[0] = p.R; dst[1] = p.G; dst[2] = p.B; dst[3] = p.A;
            }
        }
        return true;
    }

    uint32_t GetDebugErrorCount() const { return m_context.GetDebugErrorCount(); }
    bool IsRayTracingSupported() const
    {
        return m_device && m_device->IsRayTracingSupported();
    }
    Renderer::Renderer& GetRenderer() { return m_renderer; }
    const Renderer::Camera& GetCamera() const { return m_camera; }

    void Shutdown()
    {
        m_probe.reset();
        m_items.clear();
        m_renderer.Shutdown();
        m_sky.Shutdown();
        m_context.Shutdown();
        m_device.reset();
        m_window.Shutdown();
    }

private:
    Win32Window m_window;
    std::unique_ptr<RHI::RHIDevice> m_device;
    RHI::RHIContext m_context;
    Renderer::Renderer m_renderer;
    Renderer::EnvironmentMap m_sky;
    std::unique_ptr<RenderProbe> m_probe;
    Renderer::PBRMaterial m_floorMaterial;
    Renderer::PBRMaterial m_redMaterial;
    Renderer::PBRMaterial m_greenMaterial;
    Renderer::PBRMaterial m_pillarMaterial;
    std::vector<Renderer::RenderItem> m_items;
    Renderer::Camera m_camera;
};

} // namespace Aether::Test
