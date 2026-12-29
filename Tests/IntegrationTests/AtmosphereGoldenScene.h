#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "Core/Math/MathUtils.h"
#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector3.h"
#include "Core/Math/Vector4.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/PostProcess/ModernPipeline.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "Renderer/Texture/EnvironmentMap.h"
#include "Renderer/Texture/Texture2D.h"
#include "Renderer/Texture/VirtualTexture.h"
#include "Resource/Streaming/ResourceStreamer.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIContext.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "RHI/RHITypes.h"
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
    static constexpr const char* kGlobalIlluminationBaselineFileName = "GlobalIlluminationGolden.png";
    static constexpr const char* kGpuCullingBaselineFileName = "GpuCullingGolden.png";
    static constexpr const char* kGpuDrivenBaselineFileName = "GpuDrivenGolden.png";
    static constexpr const char* kLargeScaleBaselineFileName = "LargeScaleGolden.png";
    static constexpr const char* kStreamingBaselineFileName = "StreamingGolden.png";
    static constexpr const char* kMemoryOptimizationBaselineFileName =
        "MemoryOptimizationGolden.png";
    static constexpr const char* kVirtualTextureBaselineFileName =
        "VirtualTextureGolden.png";

    enum class CameraPreset
    {
        Atmosphere,         // back-lit sun, sky scattering, volumetric fog and light shafts
        Shadow,             // receiver board with visible PCSS / CSM shadow footprints
        RayTracing,         // DXR ray traced reflection and ray traced sun shadow
        GlobalIllumination, // DXR one-bounce diffuse indirect lighting
        GpuCulling,         // compute frustum/distance culling drives CPU GBuffer draws
        GpuDriven,          // compute culling + GPU-generated indirect GBuffer draws
        LargeScale,         // 29-instance array with LOD, culling and batching
        Streaming,          // distance-prioritized async detail texture streaming
        MemoryOptimization, // VRAM budget, upload-buffer pool and quality degradation
        VirtualTexture,     // virtual texture residency, feedback and VRS Tier 1
    };

    static const char* BaselineFileName(CameraPreset preset)
    {
        switch (preset)
        {
        case CameraPreset::Shadow: return kShadowBaselineFileName;
        case CameraPreset::RayTracing: return kRayTracingBaselineFileName;
        case CameraPreset::GlobalIllumination: return kGlobalIlluminationBaselineFileName;
        case CameraPreset::GpuCulling: return kGpuCullingBaselineFileName;
        case CameraPreset::GpuDriven: return kGpuDrivenBaselineFileName;
        case CameraPreset::LargeScale: return kLargeScaleBaselineFileName;
        case CameraPreset::Streaming: return kStreamingBaselineFileName;
        case CameraPreset::MemoryOptimization: return kMemoryOptimizationBaselineFileName;
        case CameraPreset::VirtualTexture: return kVirtualTextureBaselineFileName;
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

    // Enables DXR one-bounce diffuse global illumination while keeping direct
    // lighting / shadowing on the raster path so GI perturbations are isolated.
    static Renderer::Stage7Config GlobalIlluminationConfig()
    {
        Renderer::Stage7Config config = GoldenConfig();
        config.RayTracingEnabled = true;
        config.RayTracedReflection = false;
        config.RayTracedShadows = false;
        config.GlobalIlluminationEnabled = true;
        config.GIStrength = 0.45f;
        config.GIRayCount = 3;
        config.GIMaxDistance = 24.0f;
        return config;
    }

    static Renderer::Stage7Config GpuCullingConfig()
    {
        Renderer::Stage7Config config = GoldenConfig();
        config.GpuCullingEnabled = true;
        config.GpuCullingMaxDistance = 150.0f;
        return config;
    }

    static Renderer::Stage7Config GpuDrivenConfig()
    {
        Renderer::Stage7Config config = GoldenConfig();
        config.GpuCullingEnabled = true;
        config.GpuDrivenRenderingEnabled = true;
        config.GpuCullingMaxDistance = 150.0f;
        return config;
    }

    static Renderer::LargeScaleConfig LargeScaleOptimizerConfig()
    {
        Renderer::LargeScaleConfig config;
        config.Enabled = true;
        config.LodEnabled = true;
        config.LodDistance0 = 14.0f;
        config.LodDistance1 = 26.0f;
        config.MaxDistance = 180.0f;
        config.ScreenSizeThreshold = 0.0f;
        config.BatchByMesh = true;
        return config;
    }

    static Renderer::Stage7Config LargeScaleConfig()
    {
        return GoldenConfig();
    }

    static constexpr uint32_t kStreamingTextureWidth = 64u;
    static constexpr uint32_t kStreamingTextureHeight = 64u;
    static constexpr uint32_t kStreamingTextureCount = 8u;
    static constexpr uint32_t kStreamingTextureBytes =
        kStreamingTextureWidth * kStreamingTextureHeight * 4u;

    static Resource::StreamingConfig StreamingConfig()
    {
        Resource::StreamingConfig config;
        config.Enabled = true;
        config.BudgetBytes = kStreamingTextureCount * kStreamingTextureBytes * 2u;
        config.MaxLoadsPerFrame = 4;
        config.MaxEvictionsPerFrame = 4;
        config.LoadDistance = 100.0f;
        config.UnloadDistance = 120.0f;
        config.CooldownFrames = 1;
        return config;
    }

    static Renderer::Stage7Config StreamingStageConfig()
    {
        return GoldenConfig();
    }

    static Renderer::MemoryOptimizationConfig MemoryOptimizationConfig()
    {
        Renderer::MemoryOptimizationConfig config;
        config.Enabled = true;
        config.BudgetBytes = 512ull * 1024ull * 1024ull;
        config.ExternalPressureBytes = 0;
        config.DegradeThreshold = 0.9f;
        config.EnableDegrade = true;
        config.EnableUploadBufferPool = true;
        return config;
    }

    static Renderer::Stage7Config MemoryStageConfig()
    {
        return RayTracingConfig();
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

        if (uploadFence &&
            m_sphereLod0.Initialize(*m_device, *m_context.GetQueue(), *uploadFence,
                Renderer::MeshFactory::CreateSphere(1.0f, 32, 16)) &&
            m_sphereLod1.Initialize(*m_device, *m_context.GetQueue(), *uploadFence,
                Renderer::MeshFactory::CreateSphere(1.0f, 16, 8)) &&
            m_sphereLod2.Initialize(*m_device, *m_context.GetQueue(), *uploadFence,
                Renderer::MeshFactory::CreateSphere(1.0f, 8, 4)))
        {
            m_renderer.RegisterLodChain(
                &m_sphereLod0, &m_sphereLod1, &m_sphereLod2);
        }

        m_largeScaleItems = m_items;
        for (uint32_t row = 0; row < 4; ++row)
        {
            for (uint32_t col = 0; col < 6; ++col)
            {
                Renderer::RenderItem item;
                item.Mesh = m_sphereLod0.IsInitialized()
                    ? &m_sphereLod0 : &m_renderer.GetSphereMesh();
                item.PBR = ((row + col) % 2 == 0) ? &m_redMaterial : &m_greenMaterial;
                item.Model = Math::Matrix4x4::Translation(
                    -7.5f + static_cast<float>(col) * 3.0f,
                    0.5f + static_cast<float>(row) * 0.7f,
                    -4.0f - static_cast<float>(row) * 4.0f);
                item.NormalMatrix = item.Model.NormalMatrix();
                m_largeScaleItems.push_back(item);
            }
        }

        // Stage 11 resource streaming: 8 procedural high-detail albedo maps
        // stream in asynchronously and replace a shared low-detail fallback.
        m_streamingItems = m_largeScaleItems;
        m_streamUploadFence = m_device->CreateFence();
        std::vector<uint8_t> fallbackPixels(
            static_cast<std::size_t>(kStreamingTextureWidth) *
            kStreamingTextureHeight * 4u, 112u);
        for (std::size_t i = 3u; i < fallbackPixels.size(); i += 4u)
        {
            fallbackPixels[i] = 255u;
        }
        if (!m_streamUploadFence ||
            !m_fallbackTexture.Initialize(*m_device, *m_context.GetQueue(),
                *m_streamUploadFence, kStreamingTextureWidth, kStreamingTextureHeight,
                fallbackPixels.data(), fallbackPixels.size(), "Stage11StreamingFallback"))
        {
            return false;
        }
        for (uint32_t i = 0; i < kStreamingTextureCount; ++i)
        {
            Renderer::PBRMaterialDesc streamedDesc = desc;
            streamedDesc.BaseColorTexture = &m_fallbackTexture;
            Renderer::PBRMaterialParams params;
            params.BaseColor = Math::Vector4::One();
            params.Roughness = 0.55f;
            if (!m_streamedMaterials[i].Initialize(
                    *m_device, m_renderer.GetShaderCompiler(),
                    AETHER_PBR_SHADER_PATH, streamedDesc, params))
            {
                return false;
            }
        }
        std::array<bool, kStreamingTextureCount> anchorSet{};
        for (uint32_t row = 0; row < 4; ++row)
        {
            for (uint32_t col = 0; col < 6; ++col)
            {
                const uint32_t itemIndex = 5u + row * 6u + col;
                const uint32_t materialIndex = (row * 6u + col) % kStreamingTextureCount;
                m_streamingItems[itemIndex].PBR = &m_streamedMaterials[materialIndex];
                if (!anchorSet[materialIndex])
                {
                    const auto& model = m_streamingItems[itemIndex].Model;
                    m_streamAnchor[materialIndex] = {
                        model.At(3, 0), model.At(3, 1), model.At(3, 2) };
                    anchorSet[materialIndex] = true;
                }
            }
        }
        for (uint32_t i = 0; i < kStreamingTextureCount; ++i)
        {
            Resource::StreamingResourceDesc entry;
            entry.Id = "detail_" + std::to_string(i);
            entry.DebugName = entry.Id;
            entry.SizeBytes = kStreamingTextureBytes;
            entry.WorldPosition = m_streamAnchor[i];
            entry.Prepare = [i]() -> std::shared_ptr<void>
            {
                auto pixels = std::make_shared<std::vector<uint8_t>>(
                    static_cast<std::size_t>(kStreamingTextureWidth) *
                    kStreamingTextureHeight * 4u);
                const uint8_t r0 = static_cast<uint8_t>(45u + ((i * 61u) % 180u));
                const uint8_t g0 = static_cast<uint8_t>(45u + ((i * 101u) % 180u));
                const uint8_t b0 = static_cast<uint8_t>(45u + ((i * 149u) % 180u));
                for (uint32_t y = 0; y < kStreamingTextureHeight; ++y)
                {
                    for (uint32_t x = 0; x < kStreamingTextureWidth; ++x)
                    {
                        const bool check = (((x / 8u) + (y / 8u) + i) % 2u) == 0u;
                        const std::size_t offset =
                            (static_cast<std::size_t>(y) * kStreamingTextureWidth + x) * 4u;
                        (*pixels)[offset + 0u] = check ? r0 : static_cast<uint8_t>(255u - r0);
                        (*pixels)[offset + 1u] = check ? g0 : static_cast<uint8_t>(255u - g0);
                        (*pixels)[offset + 2u] = check ? b0 : static_cast<uint8_t>(255u - b0);
                        (*pixels)[offset + 3u] = 255u;
                    }
                }
                return pixels;
            };
            entry.Commit = [this, i](const std::shared_ptr<void>& payload)
            {
                const auto* pixels = static_cast<const std::vector<uint8_t>*>(payload.get());
                if (!pixels) return false;
                // Retire the previous texture without stalling the whole GPU
                // pipeline; OW-004 fence-gated release destroys it later.
                if (m_streamedTextures[i].IsInitialized())
                {
                    auto retired = std::make_shared<Renderer::Texture2D>(
                        std::move(m_streamedTextures[i]));
                    m_streamedTextures[i] = Renderer::Texture2D{};
                    m_context.DeferRelease([old = std::move(retired)]()
                    {
                        old->Shutdown();
                    });
                }
                if (!m_streamedTextures[i].Initialize(*m_device, *m_context.GetQueue(),
                        *m_streamUploadFence, kStreamingTextureWidth,
                        kStreamingTextureHeight, pixels->data(), pixels->size(),
                        "Stage11StreamedDetail", &m_context))
                {
                    return false;
                }
                return m_streamedMaterials[i].SetBaseColorTexture(&m_streamedTextures[i]);
            };
            entry.Release = [this, i]()
            {
                m_streamedMaterials[i].SetBaseColorTexture(&m_fallbackTexture);
                if (m_streamedTextures[i].IsInitialized())
                {
                    auto retired = std::make_shared<Renderer::Texture2D>(
                        std::move(m_streamedTextures[i]));
                    m_streamedTextures[i] = Renderer::Texture2D{};
                    m_context.DeferRelease([old = std::move(retired)]()
                    {
                        old->Shutdown();
                    });
                }
            };
            if (!m_streamer.Register(entry))
            {
                return false;
            }
        }

        SetCameraPreset(CameraPreset::Atmosphere);

        m_probe = std::make_unique<RenderProbe>(
            *m_device, *m_context.GetQueue(), kWidth, kHeight, ClearColor());
        return m_probe && m_probe->IsValid();
    }

    void SetCameraPreset(CameraPreset preset)
    {
        if (preset == CameraPreset::Shadow ||
            preset == CameraPreset::GpuCulling ||
            preset == CameraPreset::GpuDriven)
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
        else if (preset == CameraPreset::GlobalIllumination)
        {
            // Close framing of the colored objects and receiver board so
            // diffuse color bleeding from GI is clearly visible.
            m_camera.Position = { -1.5f, 3.0f, -6.5f };
            m_camera.LookAt({ 0.3f, -0.2f, -2.5f });
            m_camera.FovY = Aether::Math::DegreesToRadians(62.0f);
        }
        else if (preset == CameraPreset::LargeScale ||
                 preset == CameraPreset::Streaming ||
                 preset == CameraPreset::MemoryOptimization)
        {
            m_camera.Position = { 0.0f, 7.0f, 7.0f };
            m_camera.LookAt({ 0.0f, 0.0f, -8.0f });
            m_camera.FovY = Aether::Math::DegreesToRadians(70.0f);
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

    bool RenderGlobalIllumination(std::vector<uint8_t>& rgbaOut)
    {
        return RenderWithConfig(GlobalIlluminationConfig(), LightDirection(), rgbaOut);
    }

    bool RenderLargeScale(
        std::vector<uint8_t>& rgbaOut,
        const Renderer::LargeScaleConfig* optimizerConfig = nullptr)
    {
        const Renderer::LargeScaleConfig config = optimizerConfig
            ? *optimizerConfig : LargeScaleOptimizerConfig();
        return RenderWithConfig(LargeScaleConfig(), LightDirection(), rgbaOut,
            kWarmupFrames, &m_largeScaleItems, &config);
    }

    bool RenderStreaming(
        std::vector<uint8_t>& rgbaOut,
        const Resource::StreamingConfig* streamingConfig = nullptr)
    {
        const Resource::StreamingConfig config = streamingConfig
            ? *streamingConfig : StreamingConfig();
        // Start each capture from a clean residency state so different
        // streaming configs are isolated and deterministic.
        m_streamer.ReleaseAll();
        Renderer::LargeScaleConfig disabledLargeScale{};
        constexpr uint32_t kStreamingWarmupFrames = 8u;
        for (uint32_t frame = 0; frame < kStreamingWarmupFrames; ++frame)
        {
            m_streamer.Update(m_camera.Position, config);
            if (!RenderWithConfig(StreamingStageConfig(), LightDirection(), rgbaOut,
                    1u, &m_streamingItems, &disabledLargeScale))
            {
                return false;
            }
        }
        return true;
    }

    bool RenderMemoryOptimization(
        std::vector<uint8_t>& rgbaOut,
        const Renderer::MemoryOptimizationConfig* optimizationConfig = nullptr)
    {
        const Renderer::MemoryOptimizationConfig config = optimizationConfig
            ? *optimizationConfig : MemoryOptimizationConfig();
        m_renderer.SetMemoryOptimizationConfig(config);
        const Renderer::LargeScaleConfig largeScale = LargeScaleOptimizerConfig();
        return RenderWithConfig(MemoryStageConfig(), LightDirection(), rgbaOut,
            kWarmupFrames, &m_largeScaleItems, &largeScale);
    }

    // Independent Virtual Texture / VRS Tier 1 golden capture. Opt-in by design:
    // never touches the ordinary 9-preset AtmosphereGoldenScene render path.
    static bool RenderVirtualTexture(
        std::vector<uint8_t>& rgbaOut,
        uint32_t* debugErrorsOut = nullptr,
        bool vtEnabled = true,
        bool vrsEnabled = true,
        uint32_t tileSeed = 0u)
    {
        if (debugErrorsOut) *debugErrorsOut = 0u;
        Win32Window window;
        if (!window.Initialize(L"AetherEngine Virtual Texture Golden", kWidth, kHeight))
        {
            return false;
        }
        auto device = RHI::RHICreateDevice(RHI::RHIBackend::D3D12);
        auto queue = device ? device->CreateCommandQueue(
            RHI::RHICommandQueueType::Direct) : nullptr;
        auto fence = device ? device->CreateFence() : nullptr;
        Renderer::ShaderCompiler compiler;
        if (!device || !queue || !fence || !compiler.Initialize())
        {
            return false;
        }

        Renderer::VirtualTextureRenderConfig config{};
        config.Residency.RootPageCount = 2u;
        config.Residency.MipCount = 3u;
        config.Residency.PageSize = 32u;
        // Full virtual page set (4 + 16 + 64 = 84 pages) fits in the physical
        // pool so residency converges deterministically without LRU thrash.
        config.Residency.PhysicalPageCount = 96u;
        config.Residency.MaxLoadsPerFrame = 96u;
        config.Residency.MaxEvictionsPerFrame = 96u;
        config.Residency.FeedbackWidth = 32u;
        config.Residency.FeedbackHeight = 32u;
        config.ForceSoftwareFeedback = true;

        Renderer::VirtualTextureDeviceCaps caps{};
        caps.VrsTier = 1u;
        caps.SamplerFeedbackTier = 90u;
        caps.HardwareSamplerFeedbackAvailable = true;

        Renderer::VirtualTextureRenderer vt;
        const bool initialized = vt.Initialize(*device, compiler, config, caps,
            vtEnabled, vrsEnabled,
#ifdef AETHER_FULLSCREEN_SHADER_PATH
            AETHER_FULLSCREEN_SHADER_PATH,
#else
            "Shaders/Fullscreen.hlsl",
#endif
#ifdef AETHER_VIRTUAL_TEXTURE_SHADER_PATH
            AETHER_VIRTUAL_TEXTURE_SHADER_PATH,
#else
            "Shaders/VirtualTexture.hlsl",
#endif
#ifdef AETHER_VIRTUAL_TEXTURE_FEEDBACK_SHADER_PATH
            AETHER_VIRTUAL_TEXTURE_FEEDBACK_SHADER_PATH);
#else
            "Shaders/VirtualTextureFeedback.hlsl");
#endif
        if (!initialized)
        {
            return false;
        }

        RHI::RHITextureDesc colorDesc{};
        colorDesc.Width = kWidth;
        colorDesc.Height = kHeight;
        colorDesc.Format = RHI::RHIFormat::R8G8B8A8_UNORM;
        colorDesc.Usage = RHI::RHITextureUsage::RenderTarget;
        colorDesc.InitialState = RHI::RHIResourceState::RenderTarget;
        colorDesc.ClearColor = std::array<float, 4>{ 0.05f, 0.05f, 0.05f, 1.0f };
        auto renderTarget = device->CreateTexture(colorDesc);
        RHI::RHIDescriptorHeapDesc rtvDesc{};
        rtvDesc.Type = RHI::RHIDescriptorHeapType::RTV;
        rtvDesc.Capacity = 1u;
        auto rtvHeap = device->CreateDescriptorHeap(rtvDesc);
        if (!renderTarget || !rtvHeap)
        {
            vt.Shutdown();
            return false;
        }
        RHI::RHIDescriptorHandle rtv =
            rtvHeap->CreateRenderTargetView(*renderTarget, 0u);

        const uint32_t rowPitch = (kWidth * 4u + 255u) & ~255u;
        RHI::RHIBufferDesc readbackDesc{};
        readbackDesc.SizeInBytes = static_cast<uint64_t>(rowPitch) * kHeight;
        readbackDesc.Usage = RHI::RHIBufferUsage::Readback |
                             RHI::RHIBufferUsage::CopyDest;
        readbackDesc.CPUAccessible = true;
        auto readback = device->CreateBuffer(readbackDesc);
        if (!rtv.Valid || !readback)
        {
            vt.Shutdown();
            return false;
        }

        const uint32_t pageSize = config.Residency.PageSize;
        const auto tileProvider = [tileSeed, pageSize](
            const Renderer::VirtualTextureUploadRequest& request,
            std::vector<uint8_t>& tile)
        {
            tile.assign(static_cast<std::size_t>(pageSize) *
                        pageSize * 4u, 255u);
            const uint8_t red = static_cast<uint8_t>(48u +
                ((request.Key.X * 47u + request.Key.Y * 61u +
                  request.Key.MipLevel * 73u + tileSeed * 37u) & 0x7Fu));
            const uint8_t green = static_cast<uint8_t>(32u +
                ((request.Key.X * 23u + request.Key.Y * 97u +
                  request.PhysicalSlot * 31u) & 0x7Fu));
            const uint8_t blue = static_cast<uint8_t>(64u +
                ((request.Key.Y * 29u + request.Key.MipLevel * 41u +
                  request.PhysicalSlot * 17u) & 0x7Fu));
            for (std::size_t i = 0u; i < tile.size(); i += 4u)
            {
                tile[i + 0u] = red;
                tile[i + 1u] = green;
                tile[i + 2u] = blue;
            }
            return true;
        };

        // Deterministic golden residency: pre-map every virtual page from a
        // fixed CPU-side request set and disable per-frame GPU feedback writes.
        // The feedback-driven residency path remains covered by
        // Stage12VirtualTextureRender GPU integration tests.
        if (vtEnabled && vt.IsActive())
        {
            std::vector<uint32_t> fixedRequests;
            for (uint32_t mip = config.Residency.MipCount; mip-- > 0u;)
            {
                const uint32_t dim = config.Residency.RootPageCount
                    << (config.Residency.MipCount - 1u - mip);
                for (uint32_t y = 0u; y < dim; ++y)
                {
                    for (uint32_t x = 0u; x < dim; ++x)
                    {
                        fixedRequests.push_back(
                            0x80000000u | (x & 0xFFFu) | ((y & 0xFFFu) << 12u) |
                            ((mip & 0xFu) << 24u));
                    }
                }
            }
            const auto uploads = vt.GetSystem().UpdateFromFeedback(
                fixedRequests.data(), fixedRequests.size());
            for (const auto& request : uploads)
            {
                std::vector<uint8_t> tile;
                if (!tileProvider(request, tile) ||
                    !vt.UploadPhysicalPage(*queue, *fence, request.PhysicalSlot,
                        tile.data(), tile.size()))
                {
                    vt.Shutdown();
                    return false;
                }
            }
            if (!vt.UploadPageTable())
            {
                vt.Shutdown();
                return false;
            }
        }

        Renderer::VirtualTextureConstants constants =
            Renderer::VirtualTextureConstants::MakeDefault(config.Residency, vtEnabled);
        constants.Flags[1] = 0u; // disable GPU feedback writes for deterministic capture
        constexpr uint32_t kVtWarmupFrames = 8u;
        bool rendered = true;
        for (uint32_t frame = 0u; frame < kVtWarmupFrames; ++frame)
        {
            if (!vt.RenderFrame(*queue, *fence, rtv, kWidth, kHeight,
                    constants, tileProvider))
            {
                rendered = false;
                break;
            }
        }
        if (rendered)
        {
            auto list = device->CreateCommandList(RHI::RHICommandQueueType::Direct);
            rendered = list != nullptr && list->Reset();
            if (rendered)
            {
                list->TransitionBarrier(*renderTarget,
                    RHI::RHIResourceState::RenderTarget,
                    RHI::RHIResourceState::CopySource);
                list->CopyTextureToBuffer(*renderTarget, *readback, 0u, 0u,
                    kWidth, kHeight);
                list->TransitionBarrier(*renderTarget,
                    RHI::RHIResourceState::CopySource,
                    RHI::RHIResourceState::RenderTarget);
                rendered = list->Close();
                if (rendered)
                {
                    const uint64_t fenceValue = fence->GetCompletedValue() + 1u;
                    queue->Execute(*list);
                    queue->Signal(*fence, fenceValue);
                    rendered = fence->Wait(fenceValue);
                }
                list.reset();
            }
        }

        if (rendered)
        {
            const auto* bytes = static_cast<const uint8_t*>(readback->Map());
            rendered = bytes != nullptr;
            if (rendered)
            {
                rgbaOut.resize(static_cast<std::size_t>(kWidth) * kHeight * 4u);
                for (uint32_t y = 0u; y < kHeight; ++y)
                {
                    std::memcpy(rgbaOut.data() + static_cast<std::size_t>(y) * kWidth * 4u,
                        bytes + static_cast<std::size_t>(y) * rowPitch,
                        kWidth * 4u);
                }
                readback->Unmap();
            }
        }
        if (debugErrorsOut) *debugErrorsOut = device->GetDebugErrorCount();

        readback.reset();
        rtv = {};
        rtvHeap.reset();
        renderTarget.reset();
        vt.Shutdown();
        compiler.Shutdown();
        fence.reset();
        queue.reset();
        device->Shutdown();
        device.reset();
        window.Shutdown();
        return rendered;
    }

    bool RenderWithConfig(
        const Renderer::Stage7Config& config,
        const Math::Vector4& lightDirection,
        std::vector<uint8_t>& rgbaOut,
        uint32_t warmupFrames = kWarmupFrames,
        const std::vector<Renderer::RenderItem>* itemsOverride = nullptr,
        const Renderer::LargeScaleConfig* largeScaleConfig = nullptr)
    {
        const std::vector<Renderer::RenderItem>& items =
            itemsOverride ? *itemsOverride : m_items;
        if (!m_probe || items.empty()) return false;
        m_renderer.SetStage7Config(config);
        Renderer::LargeScaleConfig disabledLargeScale{};
        m_renderer.SetLargeScaleConfig(
            largeScaleConfig ? *largeScaleConfig : disabledLargeScale);
        // Keep the CSM / ray traced shadow split stable across RT on/off
        // perturbation tests so the diff isolates the ray traced contribution.
        // Only restore the standard CSM when a previous RT frame switched it,
        // so manual CSM perturbations in tests are never overwritten.
        const bool useRTCascade = config.RayTracingEnabled && config.RayTracedShadows;
        if (useRTCascade && !m_cascadeUsingRT)
        {
            m_renderer.SetCascadeShadowConfig(RayTracingCascadeConfig());
            m_cascadeUsingRT = true;
        }
        else if (!useRTCascade && m_cascadeUsingRT)
        {
            m_renderer.SetCascadeShadowConfig(CascadeConfig());
            m_cascadeUsingRT = false;
        }
        std::optional<PixelImage> last;
        for (uint32_t frame = 0; frame < warmupFrames; ++frame)
        {
            m_renderer.RenderFrameToTarget(
                m_probe->Target(), m_camera, items, ClearColor(),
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
    const Resource::StreamingStats& GetStreamingStats() const
    {
        return m_streamer.GetStats();
    }
    const Renderer::MemoryOptimizationStats& GetMemoryOptimizationStats() const
    {
        return m_renderer.GetMemoryOptimizationStats();
    }

    void Shutdown()
    {
        m_streamer.Clear();
        for (uint32_t i = 0; i < kStreamingTextureCount; ++i)
        {
            m_streamedMaterials[i].Shutdown();
            m_streamedTextures[i].Shutdown();
        }
        m_fallbackTexture.Shutdown();
        m_streamUploadFence.reset();
        m_probe.reset();
        m_items.clear();
        m_largeScaleItems.clear();
        m_streamingItems.clear();
        m_sphereLod2.Shutdown();
        m_sphereLod1.Shutdown();
        m_sphereLod0.Shutdown();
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
    std::vector<Renderer::RenderItem> m_largeScaleItems;
    std::vector<Renderer::RenderItem> m_streamingItems;
    std::unique_ptr<RHI::RHIFence> m_streamUploadFence;
    Renderer::Texture2D m_fallbackTexture;
    std::array<Renderer::Texture2D, kStreamingTextureCount> m_streamedTextures;
    std::array<Renderer::PBRMaterial, kStreamingTextureCount> m_streamedMaterials;
    std::array<Math::Vector3, kStreamingTextureCount> m_streamAnchor;
    Resource::ResourceStreamer m_streamer;
    Renderer::Mesh m_sphereLod0;
    Renderer::Mesh m_sphereLod1;
    Renderer::Mesh m_sphereLod2;
    Renderer::Camera m_camera;
    bool m_cascadeUsingRT = false;
};

} // namespace Aether::Test
