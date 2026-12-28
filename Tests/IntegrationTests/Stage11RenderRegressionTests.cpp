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
