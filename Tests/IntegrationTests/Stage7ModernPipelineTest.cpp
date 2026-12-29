#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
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

struct Stage7Harness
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
    PBRMaterial EmissiveMaterial;
    std::vector<RenderItem> Items;
    Camera ViewCamera;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Stage 7 Test", 256, 256))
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
                128, skyPixels.data(), skyPixels.size(), "Stage7TestSky") ||
            !EngineRenderer.SetEnvironmentMap(&Sky))
        {
            return false;
        }

        PBRMaterialDesc desc{};
        desc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
        desc.DepthStencilFormat = RHIFormat::D32_FLOAT;
        auto makeMaterial = [this, &desc](PBRMaterial& material,
            const Vector4& color, float metallic, float roughness,
            const Vector4& emissive = Vector4::Zero(), float emissiveIntensity = 0.0f)
        {
            PBRMaterialParams params;
            params.BaseColor = color;
            params.Metallic = metallic;
            params.Roughness = roughness;
            params.EmissiveColor = emissive;
            params.EmissiveIntensity = emissiveIntensity;
            return material.Initialize(
                *Device, EngineRenderer.GetShaderCompiler(),
                AETHER_PBR_SHADER_PATH, desc, params);
        };
        if (!makeMaterial(RedMaterial, { 0.85f, 0.12f, 0.10f, 1.0f }, 0.1f, 0.35f) ||
            !makeMaterial(GreenMaterial, { 0.12f, 0.80f, 0.25f, 1.0f }, 0.2f, 0.4f) ||
            !makeMaterial(FloorMaterial, { 0.55f, 0.55f, 0.58f, 1.0f }, 0.0f, 0.85f) ||
            !makeMaterial(EmissiveMaterial, { 1.0f, 0.9f, 0.8f, 1.0f }, 0.0f, 0.3f,
                { 1.0f, 0.85f, 0.5f, 1.0f }, 4.0f))
        {
            return false;
        }

        Items.clear();
        RenderItem item;
        item.Mesh = &EngineRenderer.GetPlaneMesh();
        item.PBR = &FloorMaterial;
        item.Model = Matrix4x4::Translation(0.0f, -1.0f, 0.0f) *
                     Matrix4x4::Scaling(14.0f, 1.0f, 14.0f);
        item.NormalMatrix = item.Model.NormalMatrix();
        Items.push_back(item);

        item.Mesh = &EngineRenderer.GetSphereMesh();
        item.PBR = &RedMaterial;
        item.Model = Matrix4x4::Translation(-1.2f, 0.0f, 0.0f) *
                     Matrix4x4::Scaling(1.0f, 1.0f, 1.0f);
        item.NormalMatrix = item.Model.NormalMatrix();
        Items.push_back(item);

        item.Mesh = &EngineRenderer.GetCubeMesh();
        item.PBR = &GreenMaterial;
        item.Model = Matrix4x4::Translation(1.3f, -0.15f, 0.4f) *
                     Matrix4x4::RotationY(DegreesToRadians(25.0f));
        item.NormalMatrix = item.Model.NormalMatrix();
        Items.push_back(item);

        item.Mesh = &EngineRenderer.GetSphereMesh();
        item.PBR = &EmissiveMaterial;
        item.Model = Matrix4x4::Translation(0.0f, 1.3f, -1.2f) *
                     Matrix4x4::Scaling(0.35f, 0.35f, 0.35f);
        item.NormalMatrix = item.Model.NormalMatrix();
        Items.push_back(item);

        ViewCamera.Position = { 0.0f, 2.4f, -6.2f };
        ViewCamera.LookAt({ 0.0f, 0.1f, 0.0f });
        ViewCamera.FovY = DegreesToRadians(55.0f);
        ViewCamera.SetAspect(1.0f);

        Probe = std::make_unique<RenderProbe>(
            *Device, *Context.GetQueue(), 256, 256, kClearColor);
        return Probe && Probe->IsValid();
    }

    PixelImage RenderWithConfig(const Stage7Config& config)
    {
        EngineRenderer.SetStage7Config(config);
        EngineRenderer.RenderFrameToTarget(
            Probe->Target(), ViewCamera, Items, kClearColor,
            kLightDirection, kLightColor, { 0.05f, 0.06f, 0.08f, 0.0f });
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

uint32_t CountChannel(const PixelImage& image, int channel, uint8_t threshold)
{
    uint32_t count = 0;
    for (uint32_t y = 0; y < image.Height(); ++y)
    {
        for (uint32_t x = 0; x < image.Width(); ++x)
        {
            const Pixel p = image.At(x, y);
            const uint8_t v = channel == 0 ? p.R : (channel == 1 ? p.G : p.B);
            if (v > threshold) ++count;
        }
    }
    return count;
}

TEST(Stage7ModernPipeline, DeferredGBufferAndLightingRenderScene)
{
    Stage7Harness harness;
    ASSERT_TRUE(harness.Initialize());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    Stage7Config config;
    config.DeferredEnabled = true;
    config.HDREnabled = true;
    const PixelImage image = harness.RenderWithConfig(config);

    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    EXPECT_GT(harness.EngineRenderer.GetModernPipeline().GetRenderGraph().GetPassCount(), 0u);
    EXPECT_GT(harness.EngineRenderer.GetModernPipeline().GetRenderGraph().GetTransitionCount(), 0u);
    EXPECT_GT(CountNonClear(image), 10000u);
    EXPECT_GT(CountChannel(image, 0, 80), 200u); // red sphere
    EXPECT_GT(CountChannel(image, 1, 80), 200u); // green cube / floor

    harness.Shutdown();
}

TEST(Stage7ModernPipeline, CombinedEffectsRenderCleanlyAcrossFrames)
{
    Stage7Harness harness;
    ASSERT_TRUE(harness.Initialize());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    Stage7Config config;
    config.DeferredEnabled = true;
    config.HDREnabled = true;
    config.SSAOEnabled = true;
    config.BloomEnabled = true;
    config.BloomThreshold = 0.8f;
    config.BloomIntensity = 0.45f;
    config.ToneMappingEnabled = true;
    config.ToneMappingMode = 1;
    config.Exposure = 1.1f;
    config.ColorGradingEnabled = true;
    config.Contrast = 1.05f;
    config.Saturation = 1.1f;
    config.TAAEnabled = true;
    config.TAABlend = 0.85f;

    harness.RenderWithConfig(config); // warm up TAA history
    harness.RenderWithConfig(config);
    const PixelImage image = harness.RenderWithConfig(config);

    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    const auto& graph = harness.EngineRenderer.GetModernPipeline().GetRenderGraph();
    EXPECT_EQ(graph.GetPassCount(), 8u);
    EXPECT_GE(graph.GetDependencyCount(), 8u);
    EXPECT_GE(graph.GetTransitionCount(), 10u);
    EXPECT_GT(CountNonClear(image), 10000u);

    harness.Shutdown();
}

TEST(Stage7ModernPipeline, ToneMappingAndExposureControlHDRBrightness)
{
    Stage7Harness harness;
    ASSERT_TRUE(harness.Initialize());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    Stage7Config base;
    base.DeferredEnabled = true;
    base.HDREnabled = true;
    base.ToneMappingEnabled = false;
    const PixelImage linear = harness.RenderWithConfig(base);

    Stage7Config aces = base;
    aces.ToneMappingEnabled = true;
    aces.ToneMappingMode = 1;
    aces.Exposure = 1.0f;
    const PixelImage tonemapped = harness.RenderWithConfig(aces);

    aces.Exposure = 0.25f;
    const PixelImage dim = harness.RenderWithConfig(aces);

    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    EXPECT_GT(CountDifferentPixels(linear, tonemapped), 5000u);
    EXPECT_GT(CountDifferentPixels(tonemapped, dim), 5000u);

    harness.Shutdown();
}

TEST(Stage7ModernPipeline, BloomColorGradingSSAOAndTAAEachAffectPixels)
{
    Stage7Harness harness;
    ASSERT_TRUE(harness.Initialize());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    Stage7Config base;
    base.DeferredEnabled = true;
    base.HDREnabled = true;
    base.ToneMappingEnabled = true;
    const PixelImage reference = harness.RenderWithConfig(base);

    Stage7Config bloom = base;
    bloom.BloomEnabled = true;
    bloom.BloomThreshold = 0.4f;
    bloom.BloomIntensity = 0.8f;
    const PixelImage withBloom = harness.RenderWithConfig(bloom);

    Stage7Config grading = base;
    grading.ColorGradingEnabled = true;
    grading.Saturation = 1.6f;
    grading.Temperature = 0.6f;
    grading.Contrast = 1.2f;
    const PixelImage withGrading = harness.RenderWithConfig(grading);

    Stage7Config ssao = base;
    ssao.SSAOEnabled = true;
    ssao.SSAORadius = 0.8f;
    ssao.SSAOStrength = 1.0f;
    const PixelImage withSSAO = harness.RenderWithConfig(ssao);

    Stage7Config taa = base;
    taa.TAAEnabled = true;
    taa.TAABlend = 0.85f;
    harness.RenderWithConfig(taa); // warm-up history
    const PixelImage withTAA = harness.RenderWithConfig(taa);

    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    EXPECT_GT(CountDifferentPixels(reference, withBloom), 20u)
        << "Bloom must add light around the emissive highlight";
    EXPECT_GT(CountDifferentPixels(reference, withGrading), 1000u)
        << "Color grading must alter contrast/saturation/white balance";
    EXPECT_GT(CountDifferentPixels(reference, withSSAO), 20u)
        << "SSAO must darken crevices around geometry contacts";
    EXPECT_GT(CountDifferentPixels(reference, withTAA), 20u)
        << "TAA jitter and temporal resolve must alter rasterized edges";

    harness.Shutdown();
}

TEST(Stage7ModernPipeline, SSAODoesNotCollapseAmbientOcclusion)
{
    Stage7Harness harness;
    ASSERT_TRUE(harness.Initialize());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    Stage7Config base;
    base.DeferredEnabled = true;
    base.HDREnabled = true;
    base.SSAOEnabled = false;
    const PixelImage reference = harness.RenderWithConfig(base);

    Stage7Config ssao = base;
    ssao.SSAOEnabled = true;
    ssao.SSAORadius = 0.8f;
    const PixelImage withSSAO = harness.RenderWithConfig(ssao);

    const auto meanLuma = [](const PixelImage& image)
    {
        double sum = 0.0;
        for (uint32_t y = 0; y < image.Height(); ++y)
        {
            for (uint32_t x = 0; x < image.Width(); ++x)
            {
                const Pixel p = image.At(x, y);
                sum += 0.2126 * p.R + 0.7152 * p.G + 0.0722 * p.B;
            }
        }
        return sum / (static_cast<double>(image.Width()) * image.Height());
    };
    const double referenceLuma = meanLuma(reference);
    const double ssaoLuma = meanLuma(withSSAO);

    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    EXPECT_GT(referenceLuma, 1.0);
    // A mis-bound SSAOBlur SRV zeroes g_SSAO, multiplying IBL/ambient by ~0
    // and collapsing the frame. Healthy SSAO only darkens crevices.
    EXPECT_GT(ssaoLuma, referenceLuma * 0.60)
        << "SSAO must not collapse ambient lighting (mean luma " << ssaoLuma
        << " vs " << referenceLuma << ")";
    EXPECT_LT(ssaoLuma, referenceLuma * 1.05)
        << "SSAO should not brighten the scene";
    EXPECT_GT(CountDifferentPixels(reference, withSSAO), 20u)
        << "SSAO must still produce visible contact occlusion";

    harness.Shutdown();
}


TEST(Stage7ModernPipeline, ForwardHDRPathWithPostProcessingAndResize)
{
    Stage7Harness harness;
    ASSERT_TRUE(harness.Initialize());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    Stage7Config config;
    config.DeferredEnabled = false; // forward GBuffer bypass
    config.HDREnabled = true;
    config.BloomEnabled = true;
    config.BloomThreshold = 0.7f;
    config.BloomIntensity = 0.5f;
    config.ToneMappingEnabled = true;
    config.ToneMappingMode = 1;
    config.ColorGradingEnabled = true;
    const PixelImage image = harness.RenderWithConfig(config);

    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    EXPECT_GT(CountNonClear(image), 10000u);
    EXPECT_GT(CountChannel(image, 0, 80), 200u);
    EXPECT_GT(CountChannel(image, 1, 80), 200u);
    // BloomBright, BloomBlurH, BloomBlurV, PostFinal (no SSAO/TAA/deferred).
    EXPECT_EQ(harness.EngineRenderer.GetModernPipeline().GetRenderGraph().GetPassCount(), 4u);

    harness.Shutdown();
}

double MeanLuma(const PixelImage& image)
{
    double sum = 0.0;
    for (uint32_t y = 0; y < image.Height(); ++y)
    {
        for (uint32_t x = 0; x < image.Width(); ++x)
        {
            const Pixel p = image.At(x, y);
            sum += 0.2126 * p.R + 0.7152 * p.G + 0.0722 * p.B;
        }
    }
    return sum / (static_cast<double>(image.Width()) * image.Height());
}

TEST(Stage7ModernPipeline, GammaEncodingBrightensACESDisplayOutput)
{
    Stage7Harness harness;
    ASSERT_TRUE(harness.Initialize());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    Stage7Config linear;
    linear.DeferredEnabled = true;
    linear.HDREnabled = true;
    linear.ToneMappingEnabled = true;
    linear.ToneMappingMode = 1;
    linear.ColorGradingEnabled = true;
    linear.Gamma = 1.0f;
    const PixelImage unencoded = harness.RenderWithConfig(linear);

    Stage7Config srgb = linear;
    srgb.Gamma = 2.2f; // default: sRGB encode after ACES tone mapping
    const PixelImage encoded = harness.RenderWithConfig(srgb);

    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    EXPECT_GT(MeanLuma(encoded), MeanLuma(unencoded) * 1.15);

    harness.Shutdown();
}

} // namespace
