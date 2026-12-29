#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "Editor/Tools/EnvironmentBrush.h"
#include "Editor/Tools/EnvironmentEditDocument.h"
#include "Editor/Tools/EnvironmentToolset.h"
#include "Editor/Tools/Rendering/EnvironmentPreview.h"
#include "Editor/UI/EditorCommandStack.h"
#include "Scene/Component/CharacterComponent.h"
#include "Scene/Component/NpcComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "World/Spline/RoadSystem.h"
#include "World/Water/WaterSystem.h"

namespace
{

using SceneWorld = Aether::Scene::World;
using namespace Aether::Editor;
using Aether::Math::Vector3;
using Aether::Scene::Serialization::JsonValue;
using Aether::Scene::Serialization::SceneSerializer;

EnvironmentEditDocument MakeDocument()
{
    EnvironmentEditDocument::Settings cfg;
    cfg.TerrainResolution = 33u;
    cfg.TerrainWorldSize = 128.0f;
    cfg.DensityResolution = 33u;
    cfg.DensityWorldSize = 128.0f;
    cfg.CellSize = 64.0f;
    EnvironmentEditDocument doc;
    doc.Initialize(cfg);
    return doc;
}

void ApplyBrush(EnvironmentToolset& tools, EnvironmentToolKind kind,
    float x, float z, int applications = 1)
{
    ASSERT_TRUE(tools.BeginStroke(kind, x, z));
    for (int i = 1; i < applications; ++i)
    {
        tools.ApplyStroke(x, z);
    }
    tools.EndStroke();
}

float HeightAt(const EnvironmentEditDocument& doc, float x, float z)
{
    return doc.Terrain.HeightAt(x, z);
}

} // namespace

TEST(Stage12EnvironmentEditorTests, BrushAffectedRangeAndFalloff)
{
    EnvironmentBrushSettings brush;
    brush.Radius = 10.0f;
    brush.Shape = BrushShape::Circle;
    brush.Falloff = BrushFalloff::Smooth;
    const std::size_t circle = EnvironmentBrush::CountAffectedSamples(
        32.0f, 32.0f, brush, 33u, 128.0f, Vector3::Zero());
    EXPECT_GT(circle, 10u);
    EXPECT_LT(circle, 100u);

    brush.Shape = BrushShape::Square;
    const std::size_t square = EnvironmentBrush::CountAffectedSamples(
        32.0f, 32.0f, brush, 33u, 128.0f, Vector3::Zero());
    EXPECT_GT(square, circle);

    EXPECT_FLOAT_EQ(EnvironmentBrush::FalloffWeight(0.0f, 10.0f, BrushFalloff::Smooth), 1.0f);
    EXPECT_FLOAT_EQ(EnvironmentBrush::FalloffWeight(10.0f, 10.0f, BrushFalloff::Linear), 0.0f);
    EXPECT_FLOAT_EQ(EnvironmentBrush::FalloffWeight(7.0f, 10.0f, BrushFalloff::Constant), 1.0f);
    EXPECT_LT(EnvironmentBrush::FalloffWeight(5.0f, 10.0f, BrushFalloff::Linear),
        EnvironmentBrush::FalloffWeight(5.0f, 10.0f, BrushFalloff::Constant));
}

TEST(Stage12EnvironmentEditorTests, TerrainSculptRaisesLowersFlattensAndSmooths)
{
    auto doc = MakeDocument();
    EditorCommandStack stack;
    EnvironmentToolset tools(doc, stack);
    const float before = HeightAt(doc, 32.0f, 32.0f);

    tools.GetBrushSettings().Shape = BrushShape::Circle;
    tools.GetBrushSettings().Falloff = BrushFalloff::Constant;
    tools.GetBrushSettings().Radius = 8.0f;
    tools.GetBrushSettings().Strength = 2.5f;
    tools.GetBrushSettings().SculptMode = TerrainBrushMode::Raise;
    ApplyBrush(tools, EnvironmentToolKind::TerrainSculpt, 32.0f, 32.0f);
    const float raised = HeightAt(doc, 32.0f, 32.0f);
    EXPECT_GT(raised, before + 2.0f);

    tools.GetBrushSettings().SculptMode = TerrainBrushMode::Lower;
    ApplyBrush(tools, EnvironmentToolKind::TerrainSculpt, 32.0f, 32.0f);
    EXPECT_NEAR(HeightAt(doc, 32.0f, 32.0f), before, 0.15f);

    tools.GetBrushSettings().SculptMode = TerrainBrushMode::Flatten;
    tools.GetBrushSettings().TargetHeight = 4.0f;
    tools.GetBrushSettings().Strength = 1.0f;
    ApplyBrush(tools, EnvironmentToolKind::TerrainSculpt, 32.0f, 32.0f);
    EXPECT_NEAR(HeightAt(doc, 32.0f, 32.0f), 4.0f, 0.15f);

    tools.GetBrushSettings().SculptMode = TerrainBrushMode::Smooth;
    ApplyBrush(tools, EnvironmentToolKind::TerrainSculpt, 32.0f, 32.0f);
    EXPECT_TRUE(doc.Terrain.IsValid());
    EXPECT_EQ(stack.GetUndoCount(), 4u);
}

TEST(Stage12EnvironmentEditorTests, TerrainPaintNormalizesFourSplatLayers)
{
    auto doc = MakeDocument();
    EditorCommandStack stack;
    EnvironmentToolset tools(doc, stack);
    tools.GetBrushSettings().Radius = 8.0f;
    tools.GetBrushSettings().Falloff = BrushFalloff::Constant;
    tools.GetBrushSettings().Strength = 0.8f;
    tools.GetBrushSettings().SplatLayer = 2u;
    ApplyBrush(tools, EnvironmentToolKind::TerrainPaint, 32.0f, 32.0f);

    float weights[Aether::Scene::TerrainComponent::kLayerCount] = {};
    doc.Terrain.LayerAt(32.0f, 32.0f, weights, 4u);
    EXPECT_GT(weights[2], 0.5f);
    EXPECT_NEAR(weights[0] + weights[1] + weights[2] + weights[3], 1.0f, 0.001f);

    for (std::size_t i = 0; i < doc.Terrain.SplatWeights.size();
        i += Aether::Scene::TerrainComponent::kLayerCount)
    {
        uint32_t sum = 0;
        for (std::size_t k = 0; k < Aether::Scene::TerrainComponent::kLayerCount; ++k)
        {
            sum += doc.Terrain.SplatWeights[i + k];
        }
        EXPECT_EQ(sum, 255u);
    }
}

TEST(Stage12EnvironmentEditorTests, VegetationBrushAddsSelectsSpeciesAndErases)
{
    auto doc = MakeDocument();
    EditorCommandStack stack;
    EnvironmentToolset tools(doc, stack);
    tools.GetBrushSettings().Radius = 10.0f;
    tools.GetBrushSettings().Falloff = BrushFalloff::Constant;
    tools.GetBrushSettings().Strength = 0.7f;
    tools.GetBrushSettings().SpeciesId = 2u;
    tools.GetBrushSettings().VegMode = VegetationBrushMode::Add;
    ApplyBrush(tools, EnvironmentToolKind::Vegetation, 32.0f, 32.0f);
    EXPECT_GT(doc.DensityMap.Sample(32.0f, 32.0f), 0.5f);

    const uint32_t res = doc.DensityMap.GetResolution();
    const uint32_t gx = static_cast<uint32_t>(std::lround(32.0f /
        (doc.DensityMap.GetWorldSize() / static_cast<float>(res - 1u))));
    const uint32_t gz = gx;
    const uint32_t centerIndex = gz * res + gx;
    EXPECT_EQ(doc.SpeciesIds[centerIndex], 2u);

    tools.GetBrushSettings().VegMode = VegetationBrushMode::Erase;
    tools.GetBrushSettings().Strength = 1.0f;
    ApplyBrush(tools, EnvironmentToolKind::Vegetation, 32.0f, 32.0f);
    EXPECT_NEAR(doc.DensityMap.Sample(32.0f, 32.0f), 0.0f, 0.001f);
}

TEST(Stage12EnvironmentEditorTests, RoadToolControlPointsTangentsAndUndo)
{
    auto doc = MakeDocument();
    EditorCommandStack stack;
    EnvironmentToolset tools(doc, stack);
    tools.GetBrushSettings().RoadId = 7u;
    ASSERT_TRUE(tools.AddRoadControlPoint({ 8.0f, 0.0f, 8.0f }));
    ASSERT_TRUE(tools.AddRoadControlPoint({ 40.0f, 0.0f, 8.0f }));
    ASSERT_TRUE(tools.AddRoadControlPoint({ 72.0f, 0.0f, 40.0f }));
    ASSERT_TRUE(tools.SetRoadTangent(1u, { 1.0f, 0.0f, 0.0f }, 12.0f));
    ASSERT_TRUE(tools.SetRoadWidth(1u, 9.0f));
    ASSERT_TRUE(tools.SetRoadSurface(1u, 1.0f));
    ASSERT_TRUE(tools.MoveRoadControlPoint(2u, { 80.0f, 0.0f, 44.0f }));
    ASSERT_TRUE(tools.InsertRoadControlPoint(1u, { 24.0f, 0.0f, 8.0f }));
    ASSERT_TRUE(tools.DeleteRoadControlPoint(1u));

    const auto* road = doc.FindRoad(7u);
    ASSERT_NE(road, nullptr);
    EXPECT_EQ(road->ControlPoints.size(), 3u);
    EXPECT_FLOAT_EQ(road->ControlPoints[0u].Position.X, 8.0f);
    EXPECT_FLOAT_EQ(road->ControlPoints[2u].Position.X, 80.0f);
    EXPECT_FLOAT_EQ(road->ControlPoints[1u].TangentLength, 12.0f);
    EXPECT_FLOAT_EQ(road->ControlPoints[1u].Width, 9.0f);
    EXPECT_FLOAT_EQ(road->ControlPoints[1u].SurfaceType, 1.0f);

    for (int i = 0; i < 9; ++i) ASSERT_TRUE(tools.Undo());
    EXPECT_TRUE(doc.Roads.empty());
    for (int i = 0; i < 9; ++i) ASSERT_TRUE(tools.Redo());
    EXPECT_EQ(doc.FindRoad(7u)->ControlPoints.size(), 3u);
}

TEST(Stage12EnvironmentEditorTests, WaterToolPlaceResizeLevelAndUndo)
{
    auto doc = MakeDocument();
    EditorCommandStack stack;
    EnvironmentToolset tools(doc, stack);
    ASSERT_TRUE(tools.PlaceWater({ 40.0f, -1.5f, 40.0f }, 18.0f, -1.5f));
    ASSERT_EQ(doc.Waters.size(), 1u);
    EXPECT_FLOAT_EQ(doc.Config.WaterLevel, -1.5f);
    const uint32_t id = doc.Waters[0].Id;
    ASSERT_TRUE(tools.ResizeWater(id, 30.0f));
    EXPECT_FLOAT_EQ(doc.Waters[0].Radius, 30.0f);
    ASSERT_TRUE(tools.SetWaterLevel(-2.0f));
    EXPECT_FLOAT_EQ(doc.Waters[0].WaterLevel, -2.0f);
    EXPECT_FLOAT_EQ(doc.Config.WaterLevel, -2.0f);
    ASSERT_TRUE(tools.RemoveWater(id));
    EXPECT_TRUE(doc.Waters.empty());

    ASSERT_TRUE(tools.Undo());
    EXPECT_EQ(doc.Waters.size(), 1u);
    EXPECT_FLOAT_EQ(doc.Waters[0].WaterLevel, -2.0f);
    ASSERT_TRUE(tools.Undo());
    EXPECT_FLOAT_EQ(doc.Config.WaterLevel, -1.5f);
    ASSERT_TRUE(tools.Undo());
    EXPECT_FLOAT_EQ(doc.Waters[0].Radius, 18.0f);
    ASSERT_TRUE(tools.Undo());
    EXPECT_TRUE(doc.Waters.empty());
}

TEST(Stage12EnvironmentEditorTests, ActorPlacementAndSceneSerializerRoundTrip)
{
    auto doc = MakeDocument();
    EditorCommandStack stack;
    EnvironmentToolset tools(doc, stack);
    SceneWorld world;
    tools.SetWorld(&world);

    tools.GetBrushSettings().Radius = 6.0f;
    tools.GetBrushSettings().Strength = 1.0f;
    ApplyBrush(tools, EnvironmentToolKind::TerrainSculpt, 32.0f, 32.0f);
    ASSERT_TRUE(tools.PlaceActor("Hero", { 16.0f, 0.0f, 24.0f }, false, ""));
    ASSERT_TRUE(tools.PlaceActor("Guard", { 48.0f, 0.0f, 48.0f }, true, "guard_patrol"));

    std::string json, error;
    ASSERT_TRUE(SceneSerializer::SaveToString(world, nullptr, "EnvScene", json, error)) << error;
    SceneWorld reloaded;
    ASSERT_TRUE(SceneSerializer::LoadFromString(reloaded, nullptr, json, error)) << error;
    EXPECT_TRUE(reloaded.FindEntityByName("__EnvironmentTerrain").IsValid());
    const auto hero = reloaded.FindEntityByName("Hero");
    ASSERT_TRUE(hero.IsValid());
    EXPECT_FLOAT_EQ(reloaded.GetComponent<Aether::Scene::TransformComponent>(hero.GetId())->Position.X,
        16.0f);
    EXPECT_NE(reloaded.GetComponent<Aether::Scene::CharacterComponent>(hero.GetId()), nullptr);
    const auto guard = reloaded.FindEntityByName("Guard");
    ASSERT_TRUE(guard.IsValid());
    ASSERT_NE(reloaded.GetComponent<Aether::Scene::NpcComponent>(guard.GetId()), nullptr);
    EXPECT_EQ(reloaded.GetComponent<Aether::Scene::NpcComponent>(guard.GetId())->BehaviorTree,
        "guard_patrol");
}

TEST(Stage12EnvironmentEditorTests, ChunkedDocumentSerializationRoundTrip)
{
    auto doc = MakeDocument();
    EditorCommandStack stack;
    EnvironmentToolset tools(doc, stack);
    tools.GetBrushSettings().Radius = 10.0f;
    tools.GetBrushSettings().Strength = 1.2f;
    tools.GetBrushSettings().SculptMode = TerrainBrushMode::Raise;
    tools.GetBrushSettings().SplatLayer = 1u;
    tools.GetBrushSettings().SpeciesId = 1u;
    ApplyBrush(tools, EnvironmentToolKind::TerrainSculpt, 48.0f, 48.0f);
    ApplyBrush(tools, EnvironmentToolKind::TerrainPaint, 48.0f, 48.0f);
    ApplyBrush(tools, EnvironmentToolKind::Vegetation, 48.0f, 48.0f);
    ASSERT_TRUE(tools.AddRoadControlPoint({ 12.0f, 0.0f, 12.0f }));
    ASSERT_TRUE(tools.AddRoadControlPoint({ 60.0f, 0.0f, 60.0f }));
    ASSERT_TRUE(tools.PlaceWater({ 96.0f, -1.0f, 96.0f }, 24.0f, -1.0f));
    ASSERT_TRUE(tools.PlaceActor("Scout", { 20.0f, 0.0f, 20.0f }, true, "villager_patrol"));

    const JsonValue root = doc.ToJson();
    ASSERT_TRUE(root.Find("cells") != nullptr);
    ASSERT_TRUE(root.Find("cells")->IsArray());
    EXPECT_GE(root.Find("cells")->Size(), 4u);
    EXPECT_TRUE(root.Find("cells")->GetArray()[0].Find("terrainHeights") != nullptr);
    EXPECT_TRUE(root.Find("cells")->GetArray()[0].Find("densityValues") != nullptr);

    const auto path = std::filesystem::temp_directory_path() /
        "AetherEnvironmentEditorRoundTrip.env.json";
    std::string error;
    ASSERT_TRUE(doc.SaveToFile(path, error)) << error;
    EnvironmentEditDocument restored;
    ASSERT_TRUE(restored.LoadFromFile(path, error)) << error;
    std::filesystem::remove(path);

    EXPECT_EQ(restored.Terrain.QuantizedHeights, doc.Terrain.QuantizedHeights);
    EXPECT_EQ(restored.Terrain.SplatWeights, doc.Terrain.SplatWeights);
    EXPECT_EQ(restored.SpeciesIds, doc.SpeciesIds);
    EXPECT_EQ(restored.Roads.size(), doc.Roads.size());
    EXPECT_EQ(restored.Waters.size(), doc.Waters.size());
    EXPECT_EQ(restored.Actors.size(), doc.Actors.size());
    EXPECT_EQ(restored.TouchedCells, doc.TouchedCells);
    EXPECT_FLOAT_EQ(restored.Config.WaterLevel, doc.Config.WaterLevel);
}

TEST(Stage12EnvironmentEditorTests, UndoRedoCoversAllFourToolFamilies)
{
    auto doc = MakeDocument();
    EditorCommandStack stack;
    EnvironmentToolset tools(doc, stack);

    const auto baseHeights = doc.Terrain.QuantizedHeights;
    const auto baseSplat = doc.Terrain.SplatWeights;
    const auto baseDensity = doc.SpeciesIds;
    tools.GetBrushSettings().Radius = 8.0f;
    tools.GetBrushSettings().Falloff = BrushFalloff::Constant;
    tools.GetBrushSettings().Strength = 0.8f;
    tools.GetBrushSettings().SpeciesId = 3u;
    ApplyBrush(tools, EnvironmentToolKind::TerrainSculpt, 32.0f, 32.0f);
    ApplyBrush(tools, EnvironmentToolKind::TerrainPaint, 32.0f, 32.0f);
    ApplyBrush(tools, EnvironmentToolKind::Vegetation, 32.0f, 32.0f);
    ASSERT_TRUE(tools.AddRoadControlPoint({ 10.0f, 0.0f, 10.0f }));
    ASSERT_TRUE(tools.AddRoadControlPoint({ 50.0f, 0.0f, 50.0f }));
    ASSERT_TRUE(tools.PlaceWater({ 64.0f, -1.0f, 64.0f }, 16.0f, -1.0f));
    ASSERT_EQ(stack.GetUndoCount(), 6u);

    for (int i = 0; i < 6; ++i) ASSERT_TRUE(tools.Undo());
    EXPECT_EQ(doc.Terrain.QuantizedHeights, baseHeights);
    EXPECT_EQ(doc.Terrain.SplatWeights, baseSplat);
    EXPECT_EQ(doc.SpeciesIds, baseDensity);
    EXPECT_TRUE(doc.Roads.empty());
    EXPECT_TRUE(doc.Waters.empty());
    EXPECT_EQ(stack.GetRedoCount(), 6u);

    for (int i = 0; i < 6; ++i) ASSERT_TRUE(tools.Redo());
    EXPECT_NE(doc.Terrain.QuantizedHeights, baseHeights);
    EXPECT_NE(doc.Terrain.SplatWeights, baseSplat);
    EXPECT_NE(doc.SpeciesIds, baseDensity);
    EXPECT_EQ(doc.Roads.size(), 1u);
    EXPECT_EQ(doc.Waters.size(), 1u);
}

TEST(Stage12EnvironmentEditorTests, EnterPlayExitPlayRestoresEditingState)
{
    auto doc = MakeDocument();
    EditorCommandStack stack;
    EnvironmentToolset tools(doc, stack);
    SceneWorld world;
    tools.SetWorld(&world);
    tools.GetBrushSettings().Radius = 8.0f;
    tools.GetBrushSettings().Strength = 1.0f;
    ApplyBrush(tools, EnvironmentToolKind::TerrainSculpt, 32.0f, 32.0f);
    ASSERT_TRUE(tools.PlaceActor("Player", { 24.0f, 0.0f, 24.0f }, false, ""));

    const auto editedHeights = doc.Terrain.QuantizedHeights;
    tools.EnterPlay();
    ASSERT_TRUE(tools.IsPlaying());
    const auto entity = world.FindEntityByName("Player");
    ASSERT_TRUE(entity.IsValid());
    world.GetComponent<Aether::Scene::TransformComponent>(entity.GetId())->Position.X = 99.0f;
    doc.Terrain.QuantizedHeights[0] = 1u;
    tools.ExitPlay();

    EXPECT_FALSE(tools.IsPlaying());
    EXPECT_EQ(doc.Terrain.QuantizedHeights, editedHeights);
    EXPECT_FLOAT_EQ(world.GetComponent<Aether::Scene::TransformComponent>(entity.GetId())
        ->Position.X, 24.0f);
}

TEST(Stage12EnvironmentEditorTests, ExpandRoadControlPointsHonorsExplicitTangents)
{
    auto doc = MakeDocument();
    RoadEditData road;
    road.RoadId = 1u;
    RoadControlPointEdit a, b;
    a.Position = { 0.0f, 0.0f, 0.0f };
    b.Position = { 20.0f, 0.0f, 0.0f };
    b.Tangent = { 0.0f, 0.0f, 1.0f };
    b.TangentLength = 9.0f;
    road.ControlPoints = { a, b };
    const auto expanded = doc.ExpandRoadControlPoints(road);
    ASSERT_EQ(expanded.size(), 4u); // 1 auto + 3 explicit Hermite handles
    EXPECT_FLOAT_EQ(expanded[1].Position.Z, -3.0f);
    EXPECT_FLOAT_EQ(expanded[2].Position.Z, 0.0f);
    EXPECT_FLOAT_EQ(expanded[3].Position.Z, 3.0f);
}

TEST(Stage12EnvironmentEditorTests, EnvironmentPreviewCpuMeshesReflectEdits)
{
    EnvironmentEditDocument untouched;
    EXPECT_TRUE(EnvironmentPreview::BuildCpuMeshes(untouched, nullptr, nullptr, nullptr).empty());

    auto doc = MakeDocument();
    EditorCommandStack stack;
    EnvironmentToolset tools(doc, stack);
    tools.GetBrushSettings().Radius = 12.0f;
    tools.GetBrushSettings().Strength = 1.0f;
    tools.GetBrushSettings().SpeciesId = 1u;
    ApplyBrush(tools, EnvironmentToolKind::TerrainSculpt, 32.0f, 32.0f);
    ApplyBrush(tools, EnvironmentToolKind::Vegetation, 32.0f, 32.0f);
    auto meshes = EnvironmentPreview::BuildCpuMeshes(doc, nullptr, nullptr, nullptr);
    ASSERT_EQ(meshes.size(), 2u);
    EXPECT_GT(meshes[0].Vertices.size(), 1000u);
    EXPECT_GT(meshes[1].Vertices.size(), 8u);
}

TEST(Stage12EnvironmentEditorTests, RoadAndWaterSystemsConsumeEditedDocument)
{
    using Aether::World::ITerrainQuery;
    using Aether::World::RoadSystem;
    using Aether::World::WaterSystem;
    class FlatTerrain final : public ITerrainQuery
    {
    public:
        float HeightAt(float, float) const noexcept override { return -3.0f; }
        Vector3 NormalAt(float, float) const noexcept override { return { 0.0f, 1.0f, 0.0f }; }
        uint32_t LayerAt(float, float, float* weights, uint32_t maxLayers) const noexcept override
        {
            const uint32_t n = std::min(4u, maxLayers);
            if (weights) for (uint32_t i = 0; i < n; ++i) weights[i] = 1.0f / n;
            return n;
        }
        bool HasTerrain() const noexcept override { return true; }
    } terrain;

    auto doc = MakeDocument();
    EditorCommandStack stack;
    EnvironmentToolset tools(doc, stack);
    ASSERT_TRUE(tools.AddRoadControlPoint({ 8.0f, 0.0f, 8.0f }));
    ASSERT_TRUE(tools.AddRoadControlPoint({ 56.0f, 0.0f, 56.0f }));
    ASSERT_TRUE(tools.PlaceWater({ 32.0f, -0.5f, 32.0f }, 20.0f, -0.5f));

    RoadSystem roads;
    roads.Initialize(&terrain);
    for (const auto& r : doc.Roads)
    {
        ASSERT_TRUE(roads.AddRoad(r.RoadId, doc.ExpandRoadControlPoints(r), r.Closed));
    }
    roads.ActivateCell(100u, 0, 0);
    roads.Update({ 32.0f, 0.0f, 32.0f });
    EXPECT_FALSE(roads.GetMesh().IsEmpty());

    WaterSystem water;
    Aether::World::WaterConfig cfg;
    cfg.WaterLevel = doc.Config.WaterLevel;
    water.Initialize(&terrain, cfg);
    water.ActivateCell(100u, 0, 0);
    water.Update({ 32.0f, 0.0f, 32.0f }, 0.0f);
    EXPECT_FALSE(water.GetMesh().IsEmpty());
    EXPECT_FLOAT_EQ(water.GetMesh().WaterLevel, -0.5f);
    EXPECT_GT(EnvironmentPreview::BuildCpuMeshes(doc, nullptr, &roads, &water).size(), 2u);
}

TEST(Stage12EnvironmentEditorTests, InvalidEditsProduceNoCommands)
{
    auto doc = MakeDocument();
    EditorCommandStack stack;
    EnvironmentToolset tools(doc, stack);
    EXPECT_FALSE(tools.DeleteRoadControlPoint(0u));
    EXPECT_FALSE(tools.ResizeWater(999u, 10.0f));
    EXPECT_FALSE(tools.RemoveWater(999u));
    EXPECT_FALSE(tools.PlaceActor("", { 0.0f, 0.0f, 0.0f }, false, ""));
    EXPECT_FALSE(tools.InsertRoadControlPoint(0u, { 0.0f, 0.0f, 0.0f }));
    EXPECT_EQ(stack.GetUndoCount(), 0u);
}
