#include <gtest/gtest.h>

#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "Core/Imaging/ImageDiff.h"
#include "Resource/Import/ImageCodec.h"
#include "AtmosphereGoldenScene.h"

namespace
{

using namespace Aether;
using namespace Aether::Test;

std::filesystem::path GoldenBaselinePath(AtmosphereGoldenScene::CameraPreset preset)
{
#ifdef AETHER_BASELINE_DIR
    return std::filesystem::path(AETHER_BASELINE_DIR) /
           AtmosphereGoldenScene::BaselineFileName(preset);
#else
    return std::filesystem::path("Tests/Baselines") /
           AtmosphereGoldenScene::BaselineFileName(preset);
#endif
}

Imaging::ImageDiffMetrics CompareWithGolden(
    const std::vector<uint8_t>& rgba, const Resource::Rgba8Image& baseline)
{
    return Imaging::ComputeImageDiff(
        rgba.data(), AtmosphereGoldenScene::kWidth * 4,
        baseline.Pixels.data(), baseline.Width * 4,
        AtmosphereGoldenScene::kWidth, AtmosphereGoldenScene::kHeight);
}

Resource::Rgba8Image LoadGolden(AtmosphereGoldenScene::CameraPreset preset)
{
    const auto path = GoldenBaselinePath(preset);
    const Resource::Rgba8Image image = Resource::LoadPngRGBA8(path);
    EXPECT_TRUE(image.Valid())
        << "Missing or invalid baseline PNG: " << path.string();
    EXPECT_EQ(image.Width, AtmosphereGoldenScene::kWidth);
    EXPECT_EQ(image.Height, AtmosphereGoldenScene::kHeight);
    return image;
}

} // namespace

TEST(Stage11RenderRegression, FixedScenesMatchGoldenImages)
{
    const Resource::Rgba8Image atmosphereGolden =
        LoadGolden(AtmosphereGoldenScene::CameraPreset::Atmosphere);
    const Resource::Rgba8Image shadowGolden =
        LoadGolden(AtmosphereGoldenScene::CameraPreset::Shadow);
    ASSERT_TRUE(atmosphereGolden.Valid() && shadowGolden.Valid());

    AtmosphereGoldenScene scene;
    ASSERT_TRUE(scene.Initialize());
    const uint32_t debugErrorsBefore = scene.GetDebugErrorCount();
    const Imaging::ImageDiffTolerance tolerance;

    for (auto preset : { AtmosphereGoldenScene::CameraPreset::Atmosphere,
                         AtmosphereGoldenScene::CameraPreset::Shadow })
    {
        scene.SetCameraPreset(preset);
        std::vector<uint8_t> rgba;
        ASSERT_TRUE(scene.Render(rgba));
        const auto& baseline = preset == AtmosphereGoldenScene::CameraPreset::Shadow
            ? shadowGolden : atmosphereGolden;
        const auto metrics = CompareWithGolden(rgba, baseline);
        EXPECT_TRUE(Imaging::IsWithinTolerance(metrics, tolerance))
            << AtmosphereGoldenScene::BaselineFileName(preset) << ": "
            << Imaging::FormatImageDiff(metrics, tolerance);
    }
    EXPECT_EQ(scene.GetDebugErrorCount(), debugErrorsBefore);
    scene.Shutdown();
}

TEST(Stage11RenderRegression, DetectsAtmosphereAndShadowRegressions)
{
    const Resource::Rgba8Image atmosphereGolden =
        LoadGolden(AtmosphereGoldenScene::CameraPreset::Atmosphere);
    const Resource::Rgba8Image shadowGolden =
        LoadGolden(AtmosphereGoldenScene::CameraPreset::Shadow);
    ASSERT_TRUE(atmosphereGolden.Valid() && shadowGolden.Valid());

    AtmosphereGoldenScene scene;
    ASSERT_TRUE(scene.Initialize());
    const uint32_t debugErrorsBefore = scene.GetDebugErrorCount();
    const Imaging::ImageDiffTolerance tolerance;
    std::vector<uint8_t> rgba;

    struct Perturbation
    {
        const char* Name;
        AtmosphereGoldenScene::CameraPreset Preset;
        Renderer::Stage7Config Config;
        Math::Vector4 LightDirection;
    };

    const auto lightDir = AtmosphereGoldenScene::LightDirection();
    auto noShafts = AtmosphereGoldenScene::GoldenConfig();
    noShafts.SunShaftsEnabled = false;
    auto noAtmosphere = AtmosphereGoldenScene::GoldenConfig();
    noAtmosphere.AtmosphereEnabled = false;
    auto wrongExposure = AtmosphereGoldenScene::GoldenConfig();
    wrongExposure.Exposure = 0.85f;
    auto noFog = AtmosphereGoldenScene::GoldenConfig();
    noFog.VolumetricFogEnabled = false;

    const std::vector<Perturbation> cases = {
        { "SunShaftsEnabled=false", AtmosphereGoldenScene::CameraPreset::Atmosphere,
          noShafts, lightDir },
        { "AtmosphereEnabled=false", AtmosphereGoldenScene::CameraPreset::Atmosphere,
          noAtmosphere, lightDir },
        { "Exposure=0.85", AtmosphereGoldenScene::CameraPreset::Atmosphere,
          wrongExposure, lightDir },
        { "SunDirectionChanged", AtmosphereGoldenScene::CameraPreset::Atmosphere,
          AtmosphereGoldenScene::GoldenConfig(), { -0.35f, -0.90f, 0.25f, 0.0f } },
        { "VolumetricFogEnabled=false", AtmosphereGoldenScene::CameraPreset::Shadow,
          noFog, lightDir },
    };

    for (const auto& item : cases)
    {
        scene.SetCameraPreset(item.Preset);
        ASSERT_TRUE(scene.RenderWithConfig(item.Config, item.LightDirection, rgba))
            << item.Name;
        const auto& baseline = item.Preset == AtmosphereGoldenScene::CameraPreset::Shadow
            ? shadowGolden : atmosphereGolden;
        const auto metrics = CompareWithGolden(rgba, baseline);
        std::cout << "[RegressionProbe] " << item.Name << " -> "
                  << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
        EXPECT_FALSE(Imaging::IsWithinTolerance(metrics, tolerance))
            << item.Name << " was not detected as a regression";
    }

    scene.SetCameraPreset(AtmosphereGoldenScene::CameraPreset::Shadow);
    auto csm = AtmosphereGoldenScene::CascadeConfig();
    csm.ShadowStrength = 0.0f;
    scene.GetRenderer().SetCascadeShadowConfig(csm);
    ASSERT_TRUE(scene.Render(rgba));
    auto metrics = CompareWithGolden(rgba, shadowGolden);
    std::cout << "[RegressionProbe] CSM ShadowStrength=0 -> "
              << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
    EXPECT_FALSE(Imaging::IsWithinTolerance(metrics, tolerance))
        << "Disabling cascade shadows was not detected as a regression";

    csm = AtmosphereGoldenScene::CascadeConfig();
    csm.PCSSMaxPenumbraTexels = 0.0f;
    scene.GetRenderer().SetCascadeShadowConfig(csm);
    ASSERT_TRUE(scene.Render(rgba));
    metrics = CompareWithGolden(rgba, shadowGolden);
    std::cout << "[RegressionProbe] PCSSMaxPenumbraTexels=0 -> "
              << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
    // PCSS penumbra softening is a deliberately subtle localized change; its
    // tight A/B pixel verification lives in Stage11CinematicTests.
    EXPECT_GT(metrics.MeanAbsoluteError, 0.05f);

    auto noVolumetricShafts = AtmosphereGoldenScene::GoldenConfig();
    noVolumetricShafts.VolumetricShaftsEnabled = false;
    ASSERT_TRUE(scene.RenderWithConfig(
        noVolumetricShafts, lightDir, rgba));
    metrics = CompareWithGolden(rgba, shadowGolden);
    std::cout << "[RegressionProbe] VolumetricShaftsEnabled=false -> "
              << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
    EXPECT_FALSE(Imaging::IsWithinTolerance(metrics, tolerance))
        << "Disabling CSM-occluded volumetric shafts was not detected as a regression";

    EXPECT_EQ(scene.GetDebugErrorCount(), debugErrorsBefore);
    scene.Shutdown();
}

TEST(Stage11RenderRegression, RayTracingSceneMatchesGoldenImage)
{
    const Resource::Rgba8Image golden =
        LoadGolden(AtmosphereGoldenScene::CameraPreset::RayTracing);
    ASSERT_TRUE(golden.Valid());

    AtmosphereGoldenScene scene;
    ASSERT_TRUE(scene.Initialize());
    if (!scene.IsRayTracingSupported())
    {
        scene.Shutdown();
        GTEST_SKIP() << "DXR Ray Tracing is unavailable on this device";
    }
    const uint32_t debugErrorsBefore = scene.GetDebugErrorCount();
    scene.SetCameraPreset(AtmosphereGoldenScene::CameraPreset::RayTracing);

    std::vector<uint8_t> rgba;
    ASSERT_TRUE(scene.RenderRayTracing(rgba));
    const auto metrics = CompareWithGolden(rgba, golden);
    const Imaging::ImageDiffTolerance tolerance;
    EXPECT_TRUE(Imaging::IsWithinTolerance(metrics, tolerance))
        << "RayTracingGolden.png: " << Imaging::FormatImageDiff(metrics, tolerance);
    EXPECT_EQ(scene.GetDebugErrorCount(), debugErrorsBefore);
    scene.Shutdown();
}

TEST(Stage11RenderRegression, DetectsRayTracingRegressions)
{
    const Resource::Rgba8Image golden =
        LoadGolden(AtmosphereGoldenScene::CameraPreset::RayTracing);
    ASSERT_TRUE(golden.Valid());

    AtmosphereGoldenScene scene;
    ASSERT_TRUE(scene.Initialize());
    if (!scene.IsRayTracingSupported())
    {
        scene.Shutdown();
        GTEST_SKIP() << "DXR Ray Tracing is unavailable on this device";
    }
    const uint32_t debugErrorsBefore = scene.GetDebugErrorCount();
    scene.SetCameraPreset(AtmosphereGoldenScene::CameraPreset::RayTracing);

    const Imaging::ImageDiffTolerance tolerance;
    const auto lightDir = AtmosphereGoldenScene::LightDirection();
    std::vector<uint8_t> rgba;

    auto noRayTracing = AtmosphereGoldenScene::RayTracingConfig();
    noRayTracing.RayTracingEnabled = false;
    auto noReflection = AtmosphereGoldenScene::RayTracingConfig();
    noReflection.RayTracedReflection = false;
    auto noShadow = AtmosphereGoldenScene::RayTracingConfig();
    noShadow.RayTracedShadows = false;
    auto weakReflection = AtmosphereGoldenScene::RayTracingConfig();
    weakReflection.RayTracedReflectionStrength = 0.15f;

    struct Perturbation
    {
        const char* Name;
        Renderer::Stage7Config Config;
    };
    const std::vector<Perturbation> cases = {
        { "RayTracingEnabled=false", noRayTracing },
        { "RayTracedReflection=false", noReflection },
        { "RayTracedShadows=false", noShadow },
        { "RayTracedReflectionStrength=0.15", weakReflection },
    };
    for (const auto& item : cases)
    {
        ASSERT_TRUE(scene.RenderWithConfig(item.Config, lightDir, rgba))
            << item.Name;
        const auto metrics = CompareWithGolden(rgba, golden);
        std::cout << "[RegressionProbe] " << item.Name << " -> "
                  << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
        EXPECT_FALSE(Imaging::IsWithinTolerance(metrics, tolerance))
            << item.Name << " was not detected as a regression";
    }
    EXPECT_EQ(scene.GetDebugErrorCount(), debugErrorsBefore);
    scene.Shutdown();
}

TEST(Stage11RenderRegression, GlobalIlluminationSceneMatchesGoldenImage)
{
    const Resource::Rgba8Image golden =
        LoadGolden(AtmosphereGoldenScene::CameraPreset::GlobalIllumination);
    ASSERT_TRUE(golden.Valid());

    AtmosphereGoldenScene scene;
    ASSERT_TRUE(scene.Initialize());
    if (!scene.IsRayTracingSupported())
    {
        scene.Shutdown();
        GTEST_SKIP() << "DXR Ray Tracing is unavailable on this device";
    }
    const uint32_t debugErrorsBefore = scene.GetDebugErrorCount();
    scene.SetCameraPreset(AtmosphereGoldenScene::CameraPreset::GlobalIllumination);

    std::vector<uint8_t> rgba;
    ASSERT_TRUE(scene.RenderGlobalIllumination(rgba));
    const auto metrics = CompareWithGolden(rgba, golden);
    const Imaging::ImageDiffTolerance tolerance;
    EXPECT_TRUE(Imaging::IsWithinTolerance(metrics, tolerance))
        << "GlobalIlluminationGolden.png: " << Imaging::FormatImageDiff(metrics, tolerance);
    EXPECT_EQ(scene.GetDebugErrorCount(), debugErrorsBefore);
    scene.Shutdown();
}

TEST(Stage11RenderRegression, DetectsGlobalIlluminationRegressions)
{
    const Resource::Rgba8Image golden =
        LoadGolden(AtmosphereGoldenScene::CameraPreset::GlobalIllumination);
    ASSERT_TRUE(golden.Valid());

    AtmosphereGoldenScene scene;
    ASSERT_TRUE(scene.Initialize());
    if (!scene.IsRayTracingSupported())
    {
        scene.Shutdown();
        GTEST_SKIP() << "DXR Ray Tracing is unavailable on this device";
    }
    const uint32_t debugErrorsBefore = scene.GetDebugErrorCount();
    scene.SetCameraPreset(AtmosphereGoldenScene::CameraPreset::GlobalIllumination);

    const Imaging::ImageDiffTolerance tolerance;
    const auto lightDir = AtmosphereGoldenScene::LightDirection();
    std::vector<uint8_t> rgba;

    auto disabled = AtmosphereGoldenScene::GlobalIlluminationConfig();
    disabled.GlobalIlluminationEnabled = false;
    auto weak = AtmosphereGoldenScene::GlobalIlluminationConfig();
    weak.GIStrength = 0.15f;
    struct Perturbation
    {
        const char* Name;
        Renderer::Stage7Config Config;
    };
    const std::vector<Perturbation> cases = {
        { "GlobalIlluminationEnabled=false", disabled },
        { "GIStrength=0.15", weak },
    };
    for (const auto& item : cases)
    {
        ASSERT_TRUE(scene.RenderWithConfig(item.Config, lightDir, rgba)) << item.Name;
        const auto metrics = CompareWithGolden(rgba, golden);
        std::cout << "[RegressionProbe] " << item.Name << " -> "
                  << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
        EXPECT_FALSE(Imaging::IsWithinTolerance(metrics, tolerance))
            << item.Name << " was not detected as a regression";
    }

    // Sampling-count / range changes are deliberately subtle local variations;
    // verify their pixel-level effect directly rather than via global tolerance.
    auto lowSamples = AtmosphereGoldenScene::GlobalIlluminationConfig();
    lowSamples.GIRayCount = 1;
    lowSamples.GIMaxDistance = 4.0f;
    ASSERT_TRUE(scene.RenderWithConfig(lowSamples, lightDir, rgba));
    const auto metrics = CompareWithGolden(rgba, golden);
    std::cout << "[RegressionProbe] GIRayCount=1,GIMaxDistance=4.0 -> "
              << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
    EXPECT_GT(metrics.MeanAbsoluteError, 0.15f);

    EXPECT_EQ(scene.GetDebugErrorCount(), debugErrorsBefore);
    scene.Shutdown();
}

TEST(Stage11RenderRegression, GpuCullingSceneMatchesGoldenImage)
{
    const Resource::Rgba8Image golden =
        LoadGolden(AtmosphereGoldenScene::CameraPreset::GpuCulling);
    ASSERT_TRUE(golden.Valid());

    AtmosphereGoldenScene scene;
    ASSERT_TRUE(scene.Initialize());
    const uint32_t debugErrorsBefore = scene.GetDebugErrorCount();
    scene.SetCameraPreset(AtmosphereGoldenScene::CameraPreset::GpuCulling);

    std::vector<uint8_t> rgba;
    ASSERT_TRUE(scene.RenderWithConfig(
        AtmosphereGoldenScene::GpuCullingConfig(),
        AtmosphereGoldenScene::LightDirection(), rgba));
    const auto metrics = CompareWithGolden(rgba, golden);
    const Imaging::ImageDiffTolerance tolerance;
    EXPECT_TRUE(Imaging::IsWithinTolerance(metrics, tolerance))
        << "GpuCullingGolden.png: " << Imaging::FormatImageDiff(metrics, tolerance);
    EXPECT_EQ(scene.GetDebugErrorCount(), debugErrorsBefore);
    scene.Shutdown();
}

TEST(Stage11RenderRegression, DetectsGpuCullingRegressions)
{
    const Resource::Rgba8Image golden =
        LoadGolden(AtmosphereGoldenScene::CameraPreset::GpuCulling);
    ASSERT_TRUE(golden.Valid());

    AtmosphereGoldenScene scene;
    ASSERT_TRUE(scene.Initialize());
    const uint32_t debugErrorsBefore = scene.GetDebugErrorCount();
    scene.SetCameraPreset(AtmosphereGoldenScene::CameraPreset::GpuCulling);

    const Imaging::ImageDiffTolerance tolerance;
    const auto lightDir = AtmosphereGoldenScene::LightDirection();
    std::vector<uint8_t> rgba;

    auto shortRange = AtmosphereGoldenScene::GpuCullingConfig();
    shortRange.GpuCullingMaxDistance = 2.5f;
    auto smallScreen = AtmosphereGoldenScene::GpuCullingConfig();
    smallScreen.GpuCullingScreenSizeThreshold = 0.6f;

    struct Perturbation
    {
        const char* Name;
        Renderer::Stage7Config Config;
    };
    const std::vector<Perturbation> cases = {
        { "GpuCullingMaxDistance=2.5", shortRange },
        { "GpuCullingScreenSizeThreshold=0.6", smallScreen },
    };
    for (const auto& item : cases)
    {
        ASSERT_TRUE(scene.RenderWithConfig(item.Config, lightDir, rgba)) << item.Name;
        const auto metrics = CompareWithGolden(rgba, golden);
        std::cout << "[RegressionProbe] " << item.Name << " -> "
                  << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
        EXPECT_FALSE(Imaging::IsWithinTolerance(metrics, tolerance))
            << item.Name << " was not detected as a regression";
    }
    EXPECT_EQ(scene.GetDebugErrorCount(), debugErrorsBefore);
    scene.Shutdown();
}

TEST(Stage11RenderRegression, GpuDrivenSceneMatchesGoldenImage)
{
    const Resource::Rgba8Image golden =
        LoadGolden(AtmosphereGoldenScene::CameraPreset::GpuDriven);
    const Resource::Rgba8Image cpuReference =
        LoadGolden(AtmosphereGoldenScene::CameraPreset::GpuCulling);
    ASSERT_TRUE(golden.Valid() && cpuReference.Valid());

    AtmosphereGoldenScene scene;
    ASSERT_TRUE(scene.Initialize());
    const uint32_t debugErrorsBefore = scene.GetDebugErrorCount();
    scene.SetCameraPreset(AtmosphereGoldenScene::CameraPreset::GpuDriven);

    std::vector<uint8_t> rgba;
    ASSERT_TRUE(scene.RenderWithConfig(
        AtmosphereGoldenScene::GpuDrivenConfig(),
        AtmosphereGoldenScene::LightDirection(), rgba));
    const Imaging::ImageDiffTolerance tolerance;
    const auto metrics = CompareWithGolden(rgba, golden);
    EXPECT_TRUE(Imaging::IsWithinTolerance(metrics, tolerance))
        << "GpuDrivenGolden.png: " << Imaging::FormatImageDiff(metrics, tolerance);
    const auto parity = CompareWithGolden(rgba, cpuReference);
    EXPECT_TRUE(Imaging::IsWithinTolerance(parity, tolerance))
        << "GPU-driven indirect path must match CPU GBuffer path: "
        << Imaging::FormatImageDiff(parity, tolerance);
    EXPECT_EQ(scene.GetDebugErrorCount(), debugErrorsBefore);
    scene.Shutdown();
}

TEST(Stage11RenderRegression, DetectsGpuDrivenRegressions)
{
    const Resource::Rgba8Image golden =
        LoadGolden(AtmosphereGoldenScene::CameraPreset::GpuDriven);
    ASSERT_TRUE(golden.Valid());

    AtmosphereGoldenScene scene;
    ASSERT_TRUE(scene.Initialize());
    const uint32_t debugErrorsBefore = scene.GetDebugErrorCount();
    scene.SetCameraPreset(AtmosphereGoldenScene::CameraPreset::GpuDriven);

    const Imaging::ImageDiffTolerance tolerance;
    const auto lightDir = AtmosphereGoldenScene::LightDirection();
    std::vector<uint8_t> rgba;

    auto shortRange = AtmosphereGoldenScene::GpuDrivenConfig();
    shortRange.GpuCullingMaxDistance = 2.5f;
    auto disabledDriven = AtmosphereGoldenScene::GpuDrivenConfig();
    disabledDriven.GpuDrivenRenderingEnabled = false;
    disabledDriven.GpuCullingMaxDistance = 2.5f;

    struct Perturbation
    {
        const char* Name;
        Renderer::Stage7Config Config;
    };
    const std::vector<Perturbation> cases = {
        { "GpuDrivenMaxDistance=2.5", shortRange },
        { "GpuDrivenRenderingEnabled=false,MaxDistance=2.5", disabledDriven },
    };
    for (const auto& item : cases)
    {
        ASSERT_TRUE(scene.RenderWithConfig(item.Config, lightDir, rgba)) << item.Name;
        const auto metrics = CompareWithGolden(rgba, golden);
        std::cout << "[RegressionProbe] " << item.Name << " -> "
                  << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
        EXPECT_FALSE(Imaging::IsWithinTolerance(metrics, tolerance))
            << item.Name << " was not detected as a regression";
    }
    EXPECT_EQ(scene.GetDebugErrorCount(), debugErrorsBefore);
    scene.Shutdown();
}

TEST(Stage11RenderRegression, LargeScaleSceneMatchesGoldenImage)
{
    const Resource::Rgba8Image golden =
        LoadGolden(AtmosphereGoldenScene::CameraPreset::LargeScale);
    ASSERT_TRUE(golden.Valid());

    AtmosphereGoldenScene scene;
    ASSERT_TRUE(scene.Initialize());
    const uint32_t debugErrorsBefore = scene.GetDebugErrorCount();
    scene.SetCameraPreset(AtmosphereGoldenScene::CameraPreset::LargeScale);

    std::vector<uint8_t> rgba;
    ASSERT_TRUE(scene.RenderLargeScale(rgba));
    const auto metrics = CompareWithGolden(rgba, golden);
    const Imaging::ImageDiffTolerance tolerance;
    EXPECT_TRUE(Imaging::IsWithinTolerance(metrics, tolerance))
        << "LargeScaleGolden.png: " << Imaging::FormatImageDiff(metrics, tolerance);

    const auto& stats = scene.GetRenderer().GetLargeScaleStats();
    EXPECT_EQ(stats.InputCount, 29u);
    EXPECT_EQ(stats.VisibleCount, 29u);
    EXPECT_GT(stats.TrianglesBefore, stats.TrianglesAfter);
    EXPECT_EQ(scene.GetDebugErrorCount(), debugErrorsBefore);
    scene.Shutdown();
}

TEST(Stage11RenderRegression, DetectsLargeScaleRegressions)
{
    const Resource::Rgba8Image golden =
        LoadGolden(AtmosphereGoldenScene::CameraPreset::LargeScale);
    ASSERT_TRUE(golden.Valid());

    AtmosphereGoldenScene scene;
    ASSERT_TRUE(scene.Initialize());
    const uint32_t debugErrorsBefore = scene.GetDebugErrorCount();
    scene.SetCameraPreset(AtmosphereGoldenScene::CameraPreset::LargeScale);

    const Imaging::ImageDiffTolerance tolerance;
    std::vector<uint8_t> rgba;

    auto shortRange = AtmosphereGoldenScene::LargeScaleOptimizerConfig();
    shortRange.MaxDistance = 15.0f;
    ASSERT_TRUE(scene.RenderLargeScale(rgba, &shortRange));
    auto metrics = CompareWithGolden(rgba, golden);
    std::cout << "[RegressionProbe] LargeScaleMaxDistance=15.0 -> "
              << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
    EXPECT_FALSE(Imaging::IsWithinTolerance(metrics, tolerance))
        << "Distance culling regression was not detected";
    EXPECT_LT(scene.GetRenderer().GetLargeScaleStats().VisibleCount, 29u);

    auto smallScreen = AtmosphereGoldenScene::LargeScaleOptimizerConfig();
    smallScreen.ScreenSizeThreshold = 0.35f;
    ASSERT_TRUE(scene.RenderLargeScale(rgba, &smallScreen));
    metrics = CompareWithGolden(rgba, golden);
    std::cout << "[RegressionProbe] LargeScaleScreenSizeThreshold=0.35 -> "
              << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
    EXPECT_FALSE(Imaging::IsWithinTolerance(metrics, tolerance))
        << "Screen-size culling regression was not detected";

    ASSERT_TRUE(scene.RenderLargeScale(rgba));
    const uint64_t lodTriangles =
        scene.GetRenderer().GetLargeScaleStats().TrianglesAfter;
    auto noLod = AtmosphereGoldenScene::LargeScaleOptimizerConfig();
    noLod.LodEnabled = false;
    ASSERT_TRUE(scene.RenderLargeScale(rgba, &noLod));
    metrics = CompareWithGolden(rgba, golden);
    std::cout << "[RegressionProbe] LargeScaleLodEnabled=false -> "
              << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
    EXPECT_GT(metrics.MeanAbsoluteError, 0.05f);
    EXPECT_GT(scene.GetRenderer().GetLargeScaleStats().TrianglesAfter, lodTriangles);

    EXPECT_EQ(scene.GetDebugErrorCount(), debugErrorsBefore);
    scene.Shutdown();
}

TEST(Stage11RenderRegression, StreamingSceneMatchesGoldenImage)
{
    const Resource::Rgba8Image golden =
        LoadGolden(AtmosphereGoldenScene::CameraPreset::Streaming);
    ASSERT_TRUE(golden.Valid());

    AtmosphereGoldenScene scene;
    ASSERT_TRUE(scene.Initialize());
    const uint32_t debugErrorsBefore = scene.GetDebugErrorCount();
    scene.SetCameraPreset(AtmosphereGoldenScene::CameraPreset::Streaming);

    std::vector<uint8_t> rgba;
    ASSERT_TRUE(scene.RenderStreaming(rgba));
    const auto metrics = CompareWithGolden(rgba, golden);
    const Imaging::ImageDiffTolerance tolerance;
    std::cout << "[GoldenMatch] Streaming -> "
              << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
    EXPECT_TRUE(Imaging::IsWithinTolerance(metrics, tolerance));
    EXPECT_EQ(scene.GetStreamingStats().ResidentCount,
              AtmosphereGoldenScene::kStreamingTextureCount);
    EXPECT_EQ(scene.GetDebugErrorCount(), debugErrorsBefore);
    scene.Shutdown();
}

TEST(Stage11RenderRegression, DetectsStreamingRegressions)
{
    const Resource::Rgba8Image golden =
        LoadGolden(AtmosphereGoldenScene::CameraPreset::Streaming);
    ASSERT_TRUE(golden.Valid());

    AtmosphereGoldenScene scene;
    ASSERT_TRUE(scene.Initialize());
    const uint32_t debugErrorsBefore = scene.GetDebugErrorCount();
    scene.SetCameraPreset(AtmosphereGoldenScene::CameraPreset::Streaming);

    const Imaging::ImageDiffTolerance tolerance;
    std::vector<uint8_t> rgba;

    auto disabled = AtmosphereGoldenScene::StreamingConfig();
    disabled.Enabled = false;
    ASSERT_TRUE(scene.RenderStreaming(rgba, &disabled));
    auto metrics = CompareWithGolden(rgba, golden);
    std::cout << "[RegressionProbe] StreamingEnabled=false -> "
              << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
    EXPECT_FALSE(Imaging::IsWithinTolerance(metrics, tolerance))
        << "Disabled streaming regression was not detected";
    EXPECT_EQ(scene.GetStreamingStats().ResidentCount, 0u);

    auto lowBudget = AtmosphereGoldenScene::StreamingConfig();
    lowBudget.BudgetBytes = AtmosphereGoldenScene::kStreamingTextureBytes * 3u;
    ASSERT_TRUE(scene.RenderStreaming(rgba, &lowBudget));
    metrics = CompareWithGolden(rgba, golden);
    std::cout << "[RegressionProbe] StreamingBudget=3 -> "
              << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
    EXPECT_FALSE(Imaging::IsWithinTolerance(metrics, tolerance))
        << "Budget eviction regression was not detected";
    EXPECT_LE(scene.GetStreamingStats().ResidentCount, 3u);

    auto throttled = AtmosphereGoldenScene::StreamingConfig();
    throttled.MaxLoadsPerFrame = 1;
    ASSERT_TRUE(scene.RenderStreaming(rgba, &throttled));
    metrics = CompareWithGolden(rgba, golden);
    std::cout << "[RegressionProbe] StreamingMaxLoadsPerFrame=1 -> "
              << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
    EXPECT_GT(metrics.MeanAbsoluteError, 0.15f);
    EXPECT_LT(scene.GetStreamingStats().ResidentCount,
              AtmosphereGoldenScene::kStreamingTextureCount);

    EXPECT_EQ(scene.GetDebugErrorCount(), debugErrorsBefore);
    scene.Shutdown();
}

TEST(Stage11RenderRegression, MemoryOptimizationSceneMatchesGoldenImage)
{
    const Resource::Rgba8Image golden =
        LoadGolden(AtmosphereGoldenScene::CameraPreset::MemoryOptimization);
    ASSERT_TRUE(golden.Valid());

    AtmosphereGoldenScene scene;
    ASSERT_TRUE(scene.Initialize());
    const uint32_t debugErrorsBefore = scene.GetDebugErrorCount();
    scene.SetCameraPreset(AtmosphereGoldenScene::CameraPreset::MemoryOptimization);

    std::vector<uint8_t> rgba;
    ASSERT_TRUE(scene.RenderMemoryOptimization(rgba));
    const auto metrics = CompareWithGolden(rgba, golden);
    const Imaging::ImageDiffTolerance tolerance;
    std::cout << "[GoldenMatch] MemoryOptimization -> "
              << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
    EXPECT_TRUE(Imaging::IsWithinTolerance(metrics, tolerance));
    const auto& stats = scene.GetMemoryOptimizationStats();
    EXPECT_EQ(stats.DegradeLevel, 0u);
    EXPECT_GE(stats.AllocationCount, 3u);
    EXPECT_GT(stats.TrackedBytes, 0u);
    EXPECT_GT(stats.PoolReuseCount, 0u);
    EXPECT_EQ(scene.GetDebugErrorCount(), debugErrorsBefore);
    scene.Shutdown();
}

TEST(Stage11RenderRegression, DetectsMemoryOptimizationRegressions)
{
    const Resource::Rgba8Image golden =
        LoadGolden(AtmosphereGoldenScene::CameraPreset::MemoryOptimization);
    ASSERT_TRUE(golden.Valid());

    AtmosphereGoldenScene scene;
    ASSERT_TRUE(scene.Initialize());
    const uint32_t debugErrorsBefore = scene.GetDebugErrorCount();
    scene.SetCameraPreset(AtmosphereGoldenScene::CameraPreset::MemoryOptimization);

    const Imaging::ImageDiffTolerance tolerance;
    std::vector<uint8_t> rgba;

    auto nearBudget = AtmosphereGoldenScene::MemoryOptimizationConfig();
    nearBudget.ExternalPressureBytes = 480ull * 1024ull * 1024ull;
    ASSERT_TRUE(scene.RenderMemoryOptimization(rgba, &nearBudget));
    auto metrics = CompareWithGolden(rgba, golden);
    std::cout << "[RegressionProbe] MemoryPressure=480MB -> "
              << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
    EXPECT_EQ(scene.GetMemoryOptimizationStats().DegradeLevel, 1u);
    EXPECT_FALSE(Imaging::IsWithinTolerance(metrics, tolerance))
        << "Tier-1 memory degradation was not detected";

    auto overBudget = AtmosphereGoldenScene::MemoryOptimizationConfig();
    overBudget.ExternalPressureBytes = 540ull * 1024ull * 1024ull;
    ASSERT_TRUE(scene.RenderMemoryOptimization(rgba, &overBudget));
    metrics = CompareWithGolden(rgba, golden);
    std::cout << "[RegressionProbe] MemoryPressure=540MB -> "
              << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
    EXPECT_EQ(scene.GetMemoryOptimizationStats().DegradeLevel, 2u);
    EXPECT_FALSE(Imaging::IsWithinTolerance(metrics, tolerance))
        << "Tier-2 memory degradation was not detected";

    auto noPool = AtmosphereGoldenScene::MemoryOptimizationConfig();
    noPool.EnableUploadBufferPool = false;
    ASSERT_TRUE(scene.RenderMemoryOptimization(rgba, &noPool));
    metrics = CompareWithGolden(rgba, golden);
    std::cout << "[RegressionProbe] UploadBufferPool=false -> "
              << Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
    EXPECT_TRUE(Imaging::IsWithinTolerance(metrics, tolerance));
    EXPECT_EQ(scene.GetMemoryOptimizationStats().PooledBytes, 0u);

    EXPECT_EQ(scene.GetDebugErrorCount(), debugErrorsBefore);
    scene.Shutdown();
}
