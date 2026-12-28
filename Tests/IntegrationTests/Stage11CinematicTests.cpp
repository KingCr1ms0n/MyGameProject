#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "Core/Math/MathUtils.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Texture/EnvironmentMap.h"
#include "RenderProbe.h"

namespace
{

using namespace Aether;
using namespace Aether::Math;
using namespace Aether::RHI;
using namespace Aether::Renderer;
using namespace Aether::Test;

constexpr float kClearColor[4] = { 0.04f, 0.06f, 0.10f, 1.0f };
constexpr Vector4 kLightDirection{ -0.45f, -0.75f, 0.48f, 0.0f };
constexpr Vector4 kLightColor{ 2.4f, 2.2f, 2.0f, 0.0f };

struct CinematicHarness
{
    Win32Window Window;
    std::unique_ptr<RHIDevice> Device;
    RHIContext Context;
    Aether::Renderer::Renderer EngineRenderer;
    EnvironmentMap Sky;
    std::unique_ptr<RenderProbe> Probe;
    PBRMaterial RedMaterial;
    PBRMaterial GreenMaterial;
    PBRMaterial FloorMaterial;
    std::vector<RenderItem> Items;
    Camera ViewCamera;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Stage 11 Cinematic Test", 256, 256))
        {
            return false;
        }
        Window.Show();
        Device = RHICreateDevice(RHIBackend::D3D12);
        if (!Device || !Context.Initialize(*Device, Window.GetHandle(), 256, 256))
        {
            return false;
        }
        if (!EngineRenderer.Initialize(*Device, Context, AETHER_BASIC_SHADER_PATH))
        {
            return false;
        }
        auto uploadFence = Device->CreateFence();
        EnvironmentMap::SkyParams skyParams{};
        skyParams.SunDirection = { 0.35f, 0.45f, 0.82f };
        const std::vector<uint16_t> skyPixels =
            EnvironmentMap::CreateProceduralSky(128, skyParams);
        if (!uploadFence || !Sky.Initialize(*Device, *Context.GetQueue(), *uploadFence,
                128, skyPixels.data(), skyPixels.size(), "Stage11CinematicSky") ||
            !EngineRenderer.SetEnvironmentMap(&Sky))
        {
            return false;
        }

        PBRMaterialDesc desc{};
        desc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
        desc.DepthStencilFormat = RHIFormat::D32_FLOAT;
        auto makeMaterial = [this, &desc](PBRMaterial& material,
            const Vector4& color, float metallic, float roughness)
        {
            PBRMaterialParams params;
            params.BaseColor = color;
            params.Metallic = metallic;
            params.Roughness = roughness;
            return material.Initialize(
                *Device, EngineRenderer.GetShaderCompiler(),
                AETHER_PBR_SHADER_PATH, desc, params);
        };
        if (!makeMaterial(RedMaterial, { 0.90f, 0.12f, 0.08f, 1.0f }, 0.0f, 0.4f) ||
            !makeMaterial(GreenMaterial, { 0.10f, 0.78f, 0.20f, 1.0f }, 0.0f, 0.4f) ||
            !makeMaterial(FloorMaterial, { 0.50f, 0.50f, 0.55f, 1.0f }, 0.0f, 0.85f))
        {
            return false;
        }

        Items.clear();
        RenderItem item;
        item.Mesh = &EngineRenderer.GetPlaneMesh();
        item.PBR = &FloorMaterial;
        item.Model = Matrix4x4::Translation(0.0f, -1.0f, 0.0f) *
                     Matrix4x4::Scaling(16.0f, 1.0f, 16.0f);
        item.NormalMatrix = item.Model.NormalMatrix();
        Items.push_back(item);

        // In-focus foreground sphere at ~4 m from the default camera (left).
        item.Mesh = &EngineRenderer.GetSphereMesh();
        item.PBR = &RedMaterial;
        item.Model = Matrix4x4::Translation(-1.4f, 0.0f, -2.0f);
        item.NormalMatrix = item.Model.NormalMatrix();
        Items.push_back(item);

        // Distant high-contrast cube at ~10 m for DOF verification (right).
        item.Mesh = &EngineRenderer.GetCubeMesh();
        item.PBR = &GreenMaterial;
        item.Model = Matrix4x4::Translation(1.4f, 0.0f, 4.0f) *
                     Matrix4x4::Scaling(1.4f, 1.4f, 1.4f);
        item.NormalMatrix = item.Model.NormalMatrix();
        Items.push_back(item);

        ViewCamera.Position = { 0.0f, 1.2f, -6.0f };
        ViewCamera.LookAt({ 0.0f, 0.1f, 0.0f });
        ViewCamera.FovY = DegreesToRadians(55.0f);
        ViewCamera.SetAspect(1.0f);

        Probe = std::make_unique<RenderProbe>(
            *Device, *Context.GetQueue(), 256, 256, kClearColor);
        return Probe && Probe->IsValid();
    }

    PixelImage RenderWithConfig(const Stage7Config& config,
                                const Vector4& lightDirection = kLightDirection)
    {
        EngineRenderer.SetStage7Config(config);
        EngineRenderer.RenderFrameToTarget(
            Probe->Target(), ViewCamera, Items, kClearColor,
            lightDirection, kLightColor, { 0.05f, 0.06f, 0.08f, 0.0f });
        return Probe->ReadPixels(Context.GetFrameCount());
    }

    void Shutdown()
    {
        Probe.reset();
        EngineRenderer.Shutdown();
        Sky.Shutdown();
        Context.Shutdown();
        Device.reset();
        Window.Shutdown();
    }
};

Stage7Config BaseConfig()
{
    Stage7Config config;
    config.DeferredEnabled = true;
    config.HDREnabled = true;
    config.ToneMappingEnabled = true;
    config.ToneMappingMode = 1;
    config.ColorGradingEnabled = true;
    config.Gamma = 2.2f;
    return config;
}

uint32_t CountNonClear(const PixelImage& image)
{
    uint32_t count = 0;
    for (uint32_t y = 0; y < image.Height(); ++y)
    {
        for (uint32_t x = 0; x < image.Width(); ++x)
        {
            const Pixel p = image.At(x, y);
            if (p.R > 20 || p.G > 20 || p.B > 20) ++count;
        }
    }
    return count;
}

float Luma(const Pixel& p)
{
    return (0.2126f * p.R + 0.7152f * p.G + 0.0722f * p.B) / 255.0f;
}

float MeanAbsoluteDifference(const PixelImage& a, const PixelImage& b)
{
    double sum = 0.0;
    const uint32_t count = a.Width() * a.Height();
    for (uint32_t y = 0; y < a.Height(); ++y)
    {
        for (uint32_t x = 0; x < a.Width(); ++x)
        {
            const Pixel pa = a.At(x, y);
            const Pixel pb = b.At(x, y);
            sum += std::abs(static_cast<int>(pa.R) - static_cast<int>(pb.R));
            sum += std::abs(static_cast<int>(pa.G) - static_cast<int>(pb.G));
            sum += std::abs(static_cast<int>(pa.B) - static_cast<int>(pb.B));
        }
    }
    return static_cast<float>(sum / (static_cast<double>(count) * 3.0));
}

float RegionMeanAbsoluteDifference(const PixelImage& a, const PixelImage& b,
                                   uint32_t x0, uint32_t y0,
                                   uint32_t x1, uint32_t y1)
{
    double sum = 0.0;
    for (uint32_t y = y0; y < y1; ++y)
        for (uint32_t x = x0; x < x1; ++x)
        {
            const Pixel pa = a.At(x, y);
            const Pixel pb = b.At(x, y);
            sum += std::abs(static_cast<int>(pa.R) - static_cast<int>(pb.R));
            sum += std::abs(static_cast<int>(pa.G) - static_cast<int>(pb.G));
            sum += std::abs(static_cast<int>(pa.B) - static_cast<int>(pb.B));
        }
    return static_cast<float>(sum / (static_cast<double>((x1 - x0) * (y1 - y0)) * 3.0));
}

float EdgeEnergy(const PixelImage& image, uint32_t x0, uint32_t y0,
                 uint32_t x1, uint32_t y1)
{
    float sum = 0.0f;
    for (uint32_t y = y0 + 1; y < y1 - 1; ++y)
    {
        for (uint32_t x = x0 + 1; x < x1 - 1; ++x)
        {
            const float c = Luma(image.At(x, y));
            sum += std::abs(c - Luma(image.At(x + 1, y)));
            sum += std::abs(c - Luma(image.At(x, y + 1)));
        }
    }
    return sum;
}

TEST(Stage11Cinematic, MotionBlurRespondsToCameraMotionOnly)
{
    CinematicHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    Stage7Config config = BaseConfig();
    config.MotionBlurEnabled = true;
    config.MotionBlurStrength = 1.0f;
    config.MotionBlurMaxVelocity = 0.1f;

    // Static camera: motion vectors are zero, so MotionBlur is a no-op.
    harness.ViewCamera.Position = { 0.0f, 1.2f, -6.0f };
    harness.ViewCamera.LookAt({ 0.0f, 0.1f, 0.0f });
    const PixelImage staticOff = harness.RenderWithConfig(BaseConfig());
    const PixelImage staticOn = harness.RenderWithConfig(config);
    const float staticDifference = MeanAbsoluteDifference(staticOff, staticOn);
    EXPECT_LT(staticDifference, 0.15f);

    // Establish a previous ViewProjection at position A, then compare frame B
    // with MotionBlur off vs on (both share the identical previous frame).
    harness.ViewCamera.Position = { 0.0f, 1.2f, -6.0f };
    harness.ViewCamera.LookAt({ 0.0f, 0.1f, 0.0f });
    (void)harness.RenderWithConfig(BaseConfig());

    harness.ViewCamera.Position = { 1.4f, 1.2f, -5.2f };
    harness.ViewCamera.LookAt({ 0.0f, 0.1f, 0.0f });
    const PixelImage movingOff = harness.RenderWithConfig(BaseConfig());
    harness.ViewCamera.Position = { 0.0f, 1.2f, -6.0f };
    harness.ViewCamera.LookAt({ 0.0f, 0.1f, 0.0f });
    (void)harness.RenderWithConfig(BaseConfig());
    harness.ViewCamera.Position = { 1.4f, 1.2f, -5.2f };
    harness.ViewCamera.LookAt({ 0.0f, 0.1f, 0.0f });
    const PixelImage movingOn = harness.RenderWithConfig(config);

    EXPECT_GT(MeanAbsoluteDifference(movingOff, movingOn),
              std::max(0.8f, staticDifference * 4.0f));
    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    harness.Shutdown();
}

TEST(Stage11Cinematic, DepthOfFieldBlursOutOfFocusBackground)
{
    CinematicHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    Stage7Config config = BaseConfig();
    config.DepthOfFieldEnabled = true;
    config.DOFFocusDistance = 4.0f;
    config.DOFFocusRange = 1.0f;
    config.DOFMaxBlurRadius = 24.0f;
    config.DOFStrength = 1.0f;

    const PixelImage sharp = harness.RenderWithConfig(BaseConfig());
    const PixelImage blurred = harness.RenderWithConfig(config);

    // Left foreground sphere is inside the focus band.
    const float fgSharp = EdgeEnergy(sharp, 20, 80, 100, 180);
    const float fgBlur = EdgeEnergy(blurred, 20, 80, 100, 180);
    EXPECT_GT(fgBlur, fgSharp * 0.80f);

    // Right distant cube (bbox 153..187 x 93..125) is strongly defocused.
    const float bgSharp = EdgeEnergy(sharp, 145, 85, 195, 135);
    const float bgBlur = EdgeEnergy(blurred, 145, 85, 195, 135);
    EXPECT_LT(bgBlur, bgSharp * 0.85f);
    EXPECT_GT(CountDifferentPixels(sharp, blurred), 200u);
    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    harness.Shutdown();
}

TEST(Stage11Cinematic, FullAtmosphericLensChainRunsWithNoDebugErrors)
{
    CinematicHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    Stage7Config config = BaseConfig();
    config.SSAOEnabled = true;
    config.BloomEnabled = true;
    config.TAAEnabled = true;
    config.AtmosphereEnabled = true;
    config.VolumetricFogEnabled = true;
    config.MotionBlurEnabled = true;
    config.DepthOfFieldEnabled = true;
    config.DOFFocusDistance = 6.0f;
    config.DOFFocusRange = 4.0f;
    config.DOFMaxBlurRadius = 4.0f;
    config.DOFStrength = 0.5f;
    harness.EngineRenderer.SetStage7Config(config);

    std::optional<PixelImage> last;
    for (uint32_t frame = 0; frame < 3; ++frame)
    {
        harness.ViewCamera.Position.X = 0.1f * static_cast<float>(frame);
        harness.ViewCamera.LookAt({ 0.0f, 0.1f, 0.0f });
        last = harness.RenderWithConfig(config);
    }
    ASSERT_TRUE(last.has_value());
    EXPECT_GT(CountNonClear(*last), 100u);
    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    harness.Shutdown();
}

TEST(Stage11Cinematic, LightShaftsAddOccludedSolarBeams)
{
    CinematicHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    harness.ViewCamera.Position = { 0.0f, 0.8f, -6.0f };
    harness.ViewCamera.LookAt({ 0.0f, 0.35f, 0.0f });
    harness.ViewCamera.FovY = DegreesToRadians(55.0f);

    // Central occluder silhouetted against the bright sun-facing sky.
    RenderItem occluder;
    occluder.Mesh = &harness.EngineRenderer.GetCubeMesh();
    occluder.PBR = &harness.GreenMaterial;
    occluder.Model = Matrix4x4::Translation(0.0f, 0.45f, -1.2f) *
                     Matrix4x4::Scaling(1.3f, 1.3f, 1.3f);
    occluder.NormalMatrix = occluder.Model.NormalMatrix();
    harness.Items.push_back(occluder);

    const Vector4 sunDir{ 0.0f, 0.18f, 0.984f, 0.0f };
    const Vector4 lightDir(-sunDir.X, -sunDir.Y, -sunDir.Z, 0.0f);
    const auto render = [&harness, &lightDir](const Stage7Config& config)
    {
        harness.EngineRenderer.SetStage7Config(config);
        harness.EngineRenderer.RenderFrameToTarget(
            harness.Probe->Target(), harness.ViewCamera, harness.Items,
            kClearColor, lightDir, kLightColor, { 0.05f, 0.06f, 0.08f, 0.0f });
        return harness.Probe->ReadPixels(harness.Context.GetFrameCount());
    };

    Stage7Config config = BaseConfig();
    config.AtmosphereEnabled = true;
    config.VolumetricFogEnabled = false;
    config.SunShaftsEnabled = true;
    config.SunShaftsStrength = 2.0f;
    config.SunShaftsDensity = 0.95f;
    config.SunShaftsDecay = 0.96f;

    Stage7Config baseline = config;
    baseline.SunShaftsEnabled = false;
    const PixelImage off = render(baseline);
    const PixelImage on = render(config);

    double sumOff = 0.0;
    double sumOn = 0.0;
    for (uint32_t y = 0; y < off.Height(); ++y)
    {
        for (uint32_t x = 0; x < off.Width(); ++x)
        {
            sumOff += Luma(off.At(x, y));
            sumOn += Luma(on.At(x, y));
        }
    }
    EXPECT_GT(sumOn, sumOff * 1.02);
    EXPECT_GT(CountDifferentPixels(off, on), 500u);
    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    harness.Shutdown();
}

} // namespace

TEST(Stage11Cinematic, PCSSSoftensDistantCasterPenumbra)
{
    CinematicHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    CascadeShadowMapConfig csm;
    csm.CascadeCount = 3;
    csm.Resolution = 512;
    csm.MaxDistance = 24.0f;
    csm.SplitLambda = 0.6f;
    csm.NormalBiasTexels = 1.5f;
    csm.DepthBiasTexels = 2.5f;
    csm.ShadowStrength = 0.95f;
    csm.PCFRadius = 1.25f;
    csm.PCSSMaxPenumbraTexels = 0.0f;
    harness.EngineRenderer.SetCascadeShadowsEnabled(true);
    harness.EngineRenderer.SetCascadeShadowConfig(csm);

    harness.Items.clear();
    RenderItem floor;
    floor.Mesh = &harness.EngineRenderer.GetPlaneMesh();
    floor.PBR = &harness.FloorMaterial;
    floor.Model = Matrix4x4::Translation(0.0f, -1.0f, 0.0f) *
                  Matrix4x4::Scaling(12.0f, 1.0f, 12.0f);
    floor.NormalMatrix = floor.Model.NormalMatrix();
    harness.Items.push_back(floor);

    // Raised caster: large receiver-to-blocker distance produces a wide
    // penumbra under PCSS, while fixed 3x3 PCF keeps a constant edge width.
    RenderItem caster;
    caster.Mesh = &harness.EngineRenderer.GetCubeMesh();
    caster.PBR = &harness.RedMaterial;
    caster.Model = Matrix4x4::Translation(0.0f, 1.8f, 0.0f) *
                   Matrix4x4::Scaling(0.9f, 0.9f, 0.9f);
    caster.NormalMatrix = caster.Model.NormalMatrix();
    harness.Items.push_back(caster);

    harness.ViewCamera.Position = { 0.0f, 6.0f, -6.0f };
    harness.ViewCamera.LookAt({ 0.0f, -1.0f, 0.0f });
    harness.ViewCamera.FovY = DegreesToRadians(55.0f);

    const Vector4 lightDir{ -0.35f, -0.90f, 0.25f, 0.0f };
    const Stage7Config config = BaseConfig();
    const PixelImage fixed = harness.RenderWithConfig(config, lightDir);

    csm.PCSSMaxPenumbraTexels = 6.0f;
    harness.EngineRenderer.SetCascadeShadowConfig(csm);
    const PixelImage soft = harness.RenderWithConfig(config, lightDir);

    // Compare only the shadow footprint: fixed PCF and PCSS agree elsewhere.
    EXPECT_GT(RegionMeanAbsoluteDifference(fixed, soft, 90, 105, 160, 140), 1.0f);
    EXPECT_GT(MeanAbsoluteDifference(fixed, soft), 0.05f);
    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    harness.Shutdown();
}

TEST(Stage11Cinematic, VolumetricShaftsAreOccludedByCascadeShadows)
{
    CinematicHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    CascadeShadowMapConfig csm;
    csm.CascadeCount = 3;
    csm.Resolution = 512;
    csm.MaxDistance = 40.0f;
    csm.NormalBiasTexels = 1.5f;
    csm.DepthBiasTexels = 2.5f;
    csm.ShadowStrength = 0.95f;
    harness.EngineRenderer.SetCascadeShadowsEnabled(true);
    harness.EngineRenderer.SetCascadeShadowConfig(csm);

    harness.Items.clear();
    RenderItem floor;
    floor.Mesh = &harness.EngineRenderer.GetPlaneMesh();
    floor.PBR = &harness.FloorMaterial;
    floor.Model = Matrix4x4::Translation(0.0f, -1.0f, 0.0f) *
                  Matrix4x4::Scaling(20.0f, 1.0f, 20.0f);
    floor.NormalMatrix = floor.Model.NormalMatrix();
    harness.Items.push_back(floor);

    // Silhouetted occluder between the camera and the low forward sun.
    RenderItem occluder;
    occluder.Mesh = &harness.EngineRenderer.GetCubeMesh();
    occluder.PBR = &harness.RedMaterial;
    occluder.Model = Matrix4x4::Translation(0.0f, 1.2f, -1.5f) *
                     Matrix4x4::Scaling(1.4f, 3.0f, 1.4f);
    occluder.NormalMatrix = occluder.Model.NormalMatrix();
    harness.Items.push_back(occluder);

    harness.ViewCamera.Position = { 0.0f, 1.2f, -6.0f };
    harness.ViewCamera.LookAt({ 0.0f, 1.0f, 0.0f });
    harness.ViewCamera.FovY = DegreesToRadians(65.0f);

    const Vector4 lightDir{ 0.0f, -0.22f, -0.975f, 0.0f };
    Stage7Config config = BaseConfig();
    config.AtmosphereEnabled = true;
    config.VolumetricFogEnabled = true;
    config.FogDensity = 0.015f;
    config.FogStepCount = 24;
    config.FogAnisotropy = 0.82f;
    config.SunShaftsEnabled = false; // isolate CSM-occluded volumetric shafts
    config.VolumetricShaftsEnabled = true;
    config.VolumetricShaftsShadowStrength = 1.0f;
    config.VolumetricShaftsBoost = 2.0f;

    Stage7Config baseline = config;
    baseline.VolumetricShaftsEnabled = false;
    const PixelImage off = harness.RenderWithConfig(baseline, lightDir);
    const PixelImage on = harness.RenderWithConfig(config, lightDir);
    Stage7Config unoccluded = config;
    unoccluded.VolumetricShaftsShadowStrength = 0.0f;
    const PixelImage noShadow = harness.RenderWithConfig(unoccluded, lightDir);

    const auto regionLuma = [](const PixelImage& img,
                               uint32_t x0, uint32_t y0,
                               uint32_t x1, uint32_t y1)
    {
        double sum = 0.0;
        for (uint32_t y = y0; y < y1; ++y)
            for (uint32_t x = x0; x < x1; ++x)
                sum += Luma(img.At(x, y));
        return sum;
    };
    // Side columns receive unoccluded sunlight scattering through the fog.
    const double litOff = regionLuma(off, 10, 50, 75, 200) +
                          regionLuma(off, 181, 50, 246, 200);
    const double litOn = regionLuma(on, 10, 50, 75, 200) +
                         regionLuma(on, 181, 50, 246, 200);
    // Central column sits in the occluder's CSM shadow.
    const double shadowOff = regionLuma(off, 110, 50, 146, 200);
    const double shadowOn = regionLuma(on, 110, 50, 146, 200);

    const double litNoShadow = regionLuma(noShadow, 10, 50, 75, 200) +
                               regionLuma(noShadow, 181, 50, 246, 200);
    // Sunlit fog receives stronger in-scattering, while the occluder's CSM
    // shadow suppresses it; removing occlusion raises the lit region further.
    EXPECT_GT(litOn - litOff, 0.0);
    EXPECT_LT(shadowOn - shadowOff, 0.0);
    EXPECT_GT(litNoShadow, litOn);
    EXPECT_GT((litOn - litOff) - (shadowOn - shadowOff), 100.0);
    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    harness.Shutdown();
}
