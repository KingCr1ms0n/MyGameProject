// OW-024 open world integration scene and golden-image regression tests.
//
// Verifies that Content/Scenes/OpenWorldTest.scene.json is a real, loadable
// second integration test base alongside ManorEstate.scene.json, that all 8
// deterministic camera presets (including two 1280x720 high resolution views)
// match their golden baselines with zero Debug Layer errors, and that each
// preset detects at least two intentional perturbations.

#include <gtest/gtest.h>

#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "Core/Imaging/ImageDiff.h"
#include "Resource/Import/ImageCodec.h"
#include "Scene/Component/CharacterComponent.h"
#include "Scene/Component/NpcComponent.h"
#include "Scene/Component/TerrainComponent.h"
#include "Scene/World.h"
#include "OpenWorldGoldenScene.h"

namespace
{

using namespace Aether;
using namespace Aether::Test;

std::filesystem::path OpenWorldBaselinePath(
    OpenWorldGoldenScene::CameraPreset preset)
{
#ifdef AETHER_BASELINE_DIR
    return std::filesystem::path(AETHER_BASELINE_DIR) /
           OpenWorldGoldenScene::BaselineFileName(preset);
#else
    return std::filesystem::path("Tests/Baselines") /
           OpenWorldGoldenScene::BaselineFileName(preset);
#endif
}

Resource::Rgba8Image LoadOpenWorldGolden(
    OpenWorldGoldenScene::CameraPreset preset)
{
    const auto path = OpenWorldBaselinePath(preset);
    const Resource::Rgba8Image image = Resource::LoadPngRGBA8(path);
    if (!image.Valid() ||
        image.Width != OpenWorldGoldenScene::Width(preset) ||
        image.Height != OpenWorldGoldenScene::Height(preset))
    {
        ADD_FAILURE() << "Missing or incompatible baseline PNG: " << path.string()
                      << " expected " << OpenWorldGoldenScene::Width(preset) << "x"
                      << OpenWorldGoldenScene::Height(preset);
        return {};
    }
    return image;
}

Imaging::ImageDiffMetrics CompareWithOpenWorldGolden(
    const std::vector<uint8_t>& rgba,
    const Resource::Rgba8Image& baseline,
    OpenWorldGoldenScene::CameraPreset preset)
{
    const uint32_t width = OpenWorldGoldenScene::Width(preset);
    const uint32_t height = OpenWorldGoldenScene::Height(preset);
    return Imaging::ComputeImageDiff(
        rgba.data(), width * 4,
        baseline.Pixels.data(), baseline.Width * 4,
        width, height);
}

} // namespace

TEST(Stage12OpenWorldRender, SceneJsonLoadsWithAllOpenWorldEntities)
{
    Scene::World world;
    std::string error;
    ASSERT_TRUE(Scene::Serialization::SceneSerializer::LoadFromFile(
        world, nullptr, OpenWorldGoldenScene::ScenePath(), error))
        << "Load error: " << error;

    uint32_t terrainChunks = 0u;
    uint32_t characters = 0u;
    uint32_t npcs = 0u;
    uint32_t vegetation = 0u;
    uint32_t water = 0u;
    uint32_t roadControls = 0u;
    uint32_t partitionMarkers = 0u;
    for (const Scene::Entity& entity : world.GetEntities())
    {
        const Scene::EntityId id = entity.GetId();
        terrainChunks += world.GetComponent<Scene::TerrainComponent>(id) ? 1u : 0u;
        characters += world.GetComponent<Scene::CharacterComponent>(id) ? 1u : 0u;
        npcs += world.GetComponent<Scene::NpcComponent>(id) ? 1u : 0u;
        const std::string& name = entity.GetName();
        vegetation += name.rfind("VegetationCluster_", 0u) == 0u ? 1u : 0u;
        water += (name == "WaterLake") ? 1u : 0u;
        roadControls += name.rfind("RoadControl_", 0u) == 0u ? 1u : 0u;
        partitionMarkers += name.rfind("PartitionBoundary_", 0u) == 0u ? 1u : 0u;
    }

    EXPECT_GE(world.GetEntityCount(), 45u);
    EXPECT_EQ(terrainChunks, 4u);
    EXPECT_EQ(characters, 1u);
    EXPECT_EQ(npcs, 3u);
    EXPECT_GE(vegetation, 16u);
    EXPECT_EQ(water, 1u);
    EXPECT_EQ(roadControls, 8u);
    EXPECT_EQ(partitionMarkers, 14u);
}

TEST(Stage12OpenWorldRender, AllEightCameraPresetsMatchGoldenBaselines)
{
    const Imaging::ImageDiffTolerance tolerance;
    OpenWorldGoldenScene scene;
    ASSERT_TRUE(scene.Initialize());
    EXPECT_EQ(scene.GetTerrainChunkCount(), 4u);
    EXPECT_EQ(scene.GetEntityCount(), 57u);
    EXPECT_GE(scene.GetItemCount(), 70u);

    for (auto preset : OpenWorldGoldenScene::AllPresets())
    {
        const Resource::Rgba8Image baseline = LoadOpenWorldGolden(preset);
        ASSERT_TRUE(baseline.Valid());
        std::vector<uint8_t> rgba;
        uint32_t debugErrors = 0u;
        ASSERT_TRUE(scene.RenderPreset(preset, rgba, {}, &debugErrors))
            << "Failed to render preset " << OpenWorldGoldenScene::PresetName(preset);
        ASSERT_EQ(rgba.size(), OpenWorldGoldenScene::ExpectedPixelCount(preset));
        EXPECT_EQ(debugErrors, 0u)
            << "Debug Layer errors at preset " << OpenWorldGoldenScene::PresetName(preset);
        const auto metrics = CompareWithOpenWorldGolden(rgba, baseline, preset);
        EXPECT_TRUE(Imaging::IsWithinTolerance(metrics, tolerance))
            << OpenWorldGoldenScene::BaselineFileName(preset) << ": "
            << Imaging::FormatImageDiff(metrics, tolerance);
    }
    EXPECT_EQ(scene.GetDebugErrorCount(), 0u);
    scene.Shutdown();
}

TEST(Stage12OpenWorldRender, HighResBaselinesAreAtLeast1280x720AndDistinct)
{
    EXPECT_EQ(OpenWorldGoldenScene::Width(OpenWorldGoldenScene::CameraPreset::HighResOverview),
        1280u);
    EXPECT_EQ(OpenWorldGoldenScene::Height(OpenWorldGoldenScene::CameraPreset::HighResOverview),
        720u);
    EXPECT_EQ(OpenWorldGoldenScene::Width(OpenWorldGoldenScene::CameraPreset::HighResGameplay),
        1280u);
    EXPECT_EQ(OpenWorldGoldenScene::Height(OpenWorldGoldenScene::CameraPreset::HighResGameplay),
        720u);

    const Resource::Rgba8Image overview = LoadOpenWorldGolden(
        OpenWorldGoldenScene::CameraPreset::HighResOverview);
    const Resource::Rgba8Image gameplay = LoadOpenWorldGolden(
        OpenWorldGoldenScene::CameraPreset::HighResGameplay);
    const Resource::Rgba8Image terrain = LoadOpenWorldGolden(
        OpenWorldGoldenScene::CameraPreset::Terrain);
    ASSERT_TRUE(overview.Valid() && gameplay.Valid() && terrain.Valid());
    const Imaging::ImageDiffTolerance tolerance;
    const auto diff = Imaging::ComputeImageDiff(
        overview.Pixels.data(), overview.Width * 4,
        gameplay.Pixels.data(), gameplay.Width * 4,
        overview.Width, overview.Height);
    EXPECT_FALSE(Imaging::IsWithinTolerance(diff, tolerance))
        << "High resolution overview and gameplay baselines must be visually distinct";
    EXPECT_NE(terrain.Width, overview.Width);
}

TEST(Stage12OpenWorldRender, PresetCapturesAreDeterministic)
{
    OpenWorldGoldenScene scene;
    ASSERT_TRUE(scene.Initialize());
    std::vector<uint8_t> first;
    std::vector<uint8_t> second;
    ASSERT_TRUE(scene.RenderPreset(
        OpenWorldGoldenScene::CameraPreset::Gameplay, first));
    ASSERT_TRUE(scene.RenderPreset(
        OpenWorldGoldenScene::CameraPreset::Gameplay, second));
    ASSERT_EQ(first.size(), second.size());
    // TAA temporal history and jitter make back-to-back captures differ by a
    // few LSBs, so determinism is asserted against a tightened regression
    // tolerance rather than exact byte equality.
    Imaging::ImageDiffTolerance strictTolerance;
    strictTolerance.MaxMeanAbsoluteError = 0.25f;
    strictTolerance.MaxP95ChannelDiff = 2u;
    strictTolerance.MaxOutlierRatio = 0.003f;
    const auto metrics = Imaging::ComputeImageDiff(
        first.data(), OpenWorldGoldenScene::kWidth * 4,
        second.data(), OpenWorldGoldenScene::kWidth * 4,
        OpenWorldGoldenScene::kWidth, OpenWorldGoldenScene::kHeight);
    EXPECT_TRUE(Imaging::IsWithinTolerance(metrics, strictTolerance))
        << "Repeated capture must stay within strict determinism tolerance: "
        << Imaging::FormatImageDiff(metrics, strictTolerance);
    EXPECT_EQ(scene.GetDebugErrorCount(), 0u);
    scene.Shutdown();
}

TEST(Stage12OpenWorldRender, EveryPresetDetectsAtLeastTwoIntentionalPerturbations)
{
    const Imaging::ImageDiffTolerance tolerance;
    OpenWorldGoldenScene scene;
    ASSERT_TRUE(scene.Initialize());

    for (auto preset : OpenWorldGoldenScene::AllPresets())
    {
        const Resource::Rgba8Image baseline = LoadOpenWorldGolden(preset);
        ASSERT_TRUE(baseline.Valid());
        std::vector<uint8_t> reference;
        ASSERT_TRUE(scene.RenderPreset(preset, reference));

        const auto perturbations = OpenWorldGoldenScene::PerturbationsFor(preset);
        ASSERT_GE(perturbations.size(), 2u);
        uint32_t detected = 0u;
        for (const auto& perturbation : perturbations)
        {
            std::vector<uint8_t> perturbed;
            uint32_t debugErrors = 0u;
            ASSERT_TRUE(scene.RenderPreset(preset, perturbed,
                perturbation.Options, &debugErrors))
                << "Failed to render perturbation " << perturbation.Name;
            EXPECT_EQ(debugErrors, 0u)
                << "Debug Layer error during perturbation " << perturbation.Name;
            const auto metrics = CompareWithOpenWorldGolden(
                perturbed, baseline, preset);
            if (!Imaging::IsWithinTolerance(metrics, tolerance))
            {
                ++detected;
            }
            else
            {
                ADD_FAILURE() << "Perturbation '" << perturbation.Name
                              << "' was not detected for preset '"
                              << OpenWorldGoldenScene::PresetName(preset) << "': "
                              << Imaging::FormatImageDiff(metrics, tolerance);
            }
        }
        EXPECT_GE(detected, 2u)
            << "Preset '" << OpenWorldGoldenScene::PresetName(preset)
            << "' must detect at least two perturbations";
    }
    EXPECT_EQ(scene.GetDebugErrorCount(), 0u);
    scene.Shutdown();
}
