#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <vector>

#include "Physics/PhysicsWorld.h"
#include "Scene/Component/PhysicsComponent.h"
#include "Scene/Component/TerrainComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"
#include "World/Terrain/ITerrainQuery.h"
#include "World/Terrain/TerrainHeightfield.h"

namespace
{

using Aether::Math::Vector3;
using Aether::Scene::Entity;
using Aether::Scene::EntityId;
using Aether::Scene::TerrainComponent;
using Aether::Scene::World;
using Aether::World::ITerrainQuery;
using Aether::World::TerrainHeightfield;

TerrainComponent MakeLinearTerrain()
{
    TerrainComponent terrain;
    terrain.Resolution = 5;
    terrain.WorldSize = 40.0f;
    terrain.MinHeight = 0.0f;
    terrain.MaxHeight = 10.0f;
    terrain.Origin = { 2.0f, 0.0f, -3.0f };
    const std::size_t n = 5u * 5u;
    terrain.QuantizedHeights.resize(n);
    terrain.SplatWeights.resize(n * 4);
    for (uint32_t z = 0; z < 5; ++z)
    {
        for (uint32_t x = 0; x < 5; ++x)
        {
            const std::size_t i = static_cast<std::size_t>(z) * 5 + x;
            const float h = static_cast<float>(x) * 2.5f;
            terrain.QuantizedHeights[i] = static_cast<uint16_t>(
                std::round((h / 10.0f) * 65535.0f));
            terrain.SplatWeights[i * 4 + 0] = 130;
            terrain.SplatWeights[i * 4 + 1] = 75;
            terrain.SplatWeights[i * 4 + 2] = 30;
            terrain.SplatWeights[i * 4 + 3] = 20;
        }
    }
    return terrain;
}

TerrainComponent MakeTerracedTerrain()
{
    TerrainComponent terrain;
    terrain.Resolution = 17;
    terrain.WorldSize = 64.0f;
    terrain.MinHeight = 0.0f;
    terrain.MaxHeight = 10.0f;
    terrain.Origin = Vector3::Zero();
    const std::size_t n = 17u * 17u;
    terrain.QuantizedHeights.resize(n);
    terrain.SplatWeights.resize(n * 4);
    for (uint32_t z = 0; z < 17; ++z)
    {
        for (uint32_t x = 0; x < 17; ++x)
        {
            const std::size_t i = static_cast<std::size_t>(z) * 17 + x;
            const float h = static_cast<float>((x / 4) + (z / 4));
            terrain.QuantizedHeights[i] = static_cast<uint16_t>(
                std::round((h / 10.0f) * 65535.0f));
            terrain.SplatWeights[i * 4 + 0] = 200;
            terrain.SplatWeights[i * 4 + 1] = 40;
            terrain.SplatWeights[i * 4 + 2] = 10;
            terrain.SplatWeights[i * 4 + 3] = 5;
        }
    }
    return terrain;
}

TEST(Stage12TerrainTests, HeightBilinearSamplingAndClamping)
{
    TerrainComponent terrain = MakeLinearTerrain();
    EXPECT_TRUE(terrain.IsValid());
    EXPECT_NEAR(terrain.Spacing(), 10.0f, 1e-5f);
    EXPECT_NEAR(terrain.HeightAt(2.0f, -3.0f), 0.0f, 1e-3f);
    EXPECT_NEAR(terrain.HeightAt(42.0f, -3.0f), 10.0f, 1e-3f);
    // Origin.X=2 and spacing=10: x=17 is grid x=1.5 -> midpoint of 2.5 and 5.0.
    EXPECT_NEAR(terrain.HeightAt(17.0f, 10.0f), 3.75f, 1e-3f);
    EXPECT_NEAR(terrain.HeightAt(22.0f, 10.0f), 5.0f, 1e-3f);
    EXPECT_NEAR(terrain.HeightAt(12.0f, 0.0f), 2.5f, 1e-3f);
    // Outside bounds clamps to edge sample.
    EXPECT_NEAR(terrain.HeightAt(-100.0f, 100.0f), 0.0f, 1e-3f);
    EXPECT_NEAR(terrain.HeightAt(100.0f, -100.0f), 10.0f, 1e-3f);
}

TEST(Stage12TerrainTests, NormalFiniteDifferenceMatchesSlope)
{
    TerrainComponent terrain = MakeLinearTerrain();
    const Vector3 normal = terrain.NormalAt(17.0f, 7.0f);
    EXPECT_NEAR(normal.Y, 1.0f / std::sqrt(1.0f + 0.25f * 0.25f), 1e-2f);
    EXPECT_NEAR(normal.X, -0.25f * normal.Y, 1e-2f);
    EXPECT_NEAR(normal.Z, 0.0f, 1e-4f);
    EXPECT_NEAR(normal.Length(), 1.0f, 1e-4f);
}

TEST(Stage12TerrainTests, LayerWeightsAreNormalizedAndBilinear)
{
    TerrainComponent terrain = MakeLinearTerrain();
    float weights[4] = {};
    EXPECT_EQ(terrain.LayerAt(17.0f, 7.0f, weights, 4), 4u);
    float sum = 0.0f;
    for (float w : weights) sum += w;
    EXPECT_NEAR(sum, 1.0f, 1e-4f);
    EXPECT_NEAR(weights[0], 130.0f / 255.0f, 1e-4f);
    EXPECT_NEAR(weights[1], 75.0f / 255.0f, 1e-4f);
    EXPECT_NEAR(weights[2], 30.0f / 255.0f, 1e-4f);
    EXPECT_NEAR(weights[3], 20.0f / 255.0f, 1e-4f);
    EXPECT_EQ(terrain.LayerAt(17.0f, 7.0f, weights, 2), 2u);
    EXPECT_EQ(terrain.LayerAt(17.0f, 7.0f, nullptr, 4), 4u);
}

TEST(Stage12TerrainTests, CompressionRoundTripIsLossless)
{
    // Terraced heights contain long runs so the RLE branch is exercised.
    TerrainComponent terrain = MakeTerracedTerrain();
    std::vector<uint8_t> blob;
    ASSERT_TRUE(terrain.Serialize(blob));
    EXPECT_LT(blob.size(),
        terrain.QuantizedHeights.size() * 2 + terrain.SplatWeights.size());
    uint32_t encoding = 0;
    std::memcpy(&encoding, blob.data() + 40, sizeof(encoding));
    EXPECT_EQ(encoding, 1u);

    TerrainComponent restored;
    ASSERT_TRUE(restored.Deserialize(blob.data(), blob.size()));
    EXPECT_EQ(restored.Resolution, terrain.Resolution);
    EXPECT_FLOAT_EQ(restored.WorldSize, terrain.WorldSize);
    EXPECT_FLOAT_EQ(restored.MinHeight, terrain.MinHeight);
    EXPECT_FLOAT_EQ(restored.MaxHeight, terrain.MaxHeight);
    EXPECT_EQ(restored.QuantizedHeights, terrain.QuantizedHeights);
    EXPECT_EQ(restored.SplatWeights, terrain.SplatWeights);
    for (float x : { -10.0f, 0.0f, 15.0f, 32.0f, 70.0f })
    {
        EXPECT_NEAR(restored.HeightAt(x, 24.0f), terrain.HeightAt(x, 24.0f), 1e-5f);
    }

    // Incompressible procedural heights fall back to raw uint16 without loss.
    TerrainComponent procedural;
    procedural.GenerateProcedural(33, 256.0f, 10.0f);
    std::vector<uint8_t> rawBlob;
    ASSERT_TRUE(procedural.Serialize(rawBlob));
    std::memcpy(&encoding, rawBlob.data() + 40, sizeof(encoding));
    EXPECT_EQ(encoding, 0u);
    EXPECT_LE(rawBlob.size(), 48 + procedural.QuantizedHeights.size() * 2 +
        procedural.SplatWeights.size());
    TerrainComponent rawRestored;
    ASSERT_TRUE(rawRestored.Deserialize(rawBlob.data(), rawBlob.size()));
    EXPECT_EQ(rawRestored.QuantizedHeights, procedural.QuantizedHeights);
    EXPECT_EQ(rawRestored.SplatWeights, procedural.SplatWeights);
}

TEST(Stage12TerrainTests, CorruptedBlobIsRejected)
{
    TerrainComponent terrain = MakeLinearTerrain();
    std::vector<uint8_t> blob;
    ASSERT_TRUE(terrain.Serialize(blob));
    TerrainComponent restored;
    EXPECT_FALSE(restored.Deserialize(nullptr, blob.size()));
    EXPECT_FALSE(restored.Deserialize(blob.data(), 10));
    blob[0] = 'X';
    EXPECT_FALSE(restored.Deserialize(blob.data(), blob.size()));
    blob[0] = 'A';
    blob[blob.size() - 1] ^= 0xFF;
    // Index 0..3 weights are intact; corruption of last weight still deserializes
    // with normalized weights, so verify truncated RLE is rejected separately.
    std::vector<uint8_t> truncated(blob.begin(), blob.begin() + blob.size() - 8);
    EXPECT_FALSE(restored.Deserialize(truncated.data(), truncated.size()));
}

TEST(Stage12TerrainTests, CollisionMeshMatchesHeightfieldAndWinding)
{
    TerrainComponent terrain = MakeLinearTerrain();
    TerrainHeightfield query(terrain);
    std::vector<Vector3> vertices;
    std::vector<uint32_t> indices;
    query.BuildCollisionMesh(vertices, indices);
    EXPECT_EQ(vertices.size(), 25u);
    EXPECT_EQ(indices.size(), 32u * 3u / 2u * 2u); // 16 quads * 6 indices = 96
    for (const Vector3& v : vertices)
    {
        EXPECT_NEAR(v.Y, query.HeightAt(v.X, v.Z), 1e-4f);
    }
    for (std::size_t i = 0; i < indices.size(); i += 3)
    {
        const Vector3 e1 = vertices[indices[i + 1]] - vertices[indices[i]];
        const Vector3 e2 = vertices[indices[i + 2]] - vertices[indices[i]];
        const Vector3 cross = e1.Cross(e2);
        EXPECT_GE(cross.Y, -1e-4f);
    }
}

TEST(Stage12TerrainTests, ITerrainQueryContractAndHeightAt)
{
    TerrainComponent terrain;
    terrain.GenerateProcedural(17, 128.0f, 8.0f);
    const ITerrainQuery& query = TerrainHeightfield(terrain);
    EXPECT_TRUE(query.HasTerrain());
    EXPECT_NEAR(query.HeightAt(32.0f, 48.0f), terrain.HeightAt(32.0f, 48.0f), 1e-5f);
    const Vector3 n = query.NormalAt(32.0f, 48.0f);
    EXPECT_NEAR(n.Y, terrain.NormalAt(32.0f, 48.0f).Y, 1e-5f);
    float weights[4] = {};
    EXPECT_EQ(query.LayerAt(32.0f, 48.0f, weights, 4), 4u);
    EXPECT_NEAR(weights[0] + weights[1] + weights[2] + weights[3], 1.0f, 1e-4f);

    TerrainComponent empty;
    const ITerrainQuery& invalid = TerrainHeightfield(empty);
    EXPECT_FALSE(invalid.HasTerrain());
    EXPECT_FLOAT_EQ(invalid.HeightAt(0.0f, 0.0f), 0.0f);
    EXPECT_FLOAT_EQ(invalid.NormalAt(0.0f, 0.0f).Y, 1.0f);
    EXPECT_EQ(invalid.LayerAt(0.0f, 0.0f, weights, 4), 0u);
}

TEST(Stage12TerrainTests, PhysicsStaticTerrainCollisionRayCast)
{
    TerrainComponent terrain = MakeLinearTerrain();
    TerrainHeightfield query(terrain);
    std::vector<Vector3> vertices;
    std::vector<uint32_t> indices;
    query.BuildCollisionMesh(vertices, indices);

    World world;
    Entity entity = world.CreateEntity("Terrain");
    auto& physics = world.AddComponent<Aether::Scene::PhysicsComponent>(entity.GetId());
    physics.Shape = Aether::Scene::PhysicsComponent::ShapeType::Mesh;
    physics.Motion = Aether::Scene::PhysicsComponent::MotionType::Static;
    Aether::Physics::PhysicsWorld physicsWorld;
    ASSERT_TRUE(physicsWorld.Initialize());
    physicsWorld.RegisterStaticMesh(entity.GetId(), vertices, indices);
    ASSERT_TRUE(physicsWorld.SyncWorld(world));

    Aether::Physics::RayCastHit hit;
    ASSERT_TRUE(physicsWorld.RayCast({ 17.0f, 30.0f, 7.0f },
        { 0.0f, -1.0f, 0.0f }, 100.0f, hit));
    EXPECT_EQ(hit.Entity, entity.GetId());
    EXPECT_NEAR(hit.Position.Y, terrain.HeightAt(17.0f, 7.0f), 0.35f);
    EXPECT_GE(hit.Normal.Y, 0.8f);
}

TEST(Stage12TerrainTests, TerrainComponentSceneSerializerRoundTrip)
{
    const std::filesystem::path dir =
        std::filesystem::path(AETHER_TEST_TEMP_DIR) / "Stage12Terrain";
    std::filesystem::create_directories(dir);
    const std::filesystem::path file = dir / "TerrainRoundTrip.scene.json";

    World world;
    Entity entity = world.CreateEntity("Landscape");
    auto& terrain = world.AddComponent<TerrainComponent>(entity.GetId());
    terrain.GenerateProcedural(33, 256.0f, 10.0f);

    std::string json;
    std::string error;
    ASSERT_TRUE(Aether::Scene::Serialization::SceneSerializer::SaveToString(
        world, nullptr, "TerrainRoundTrip", json, error)) << error;
    EXPECT_NE(json.find("\"terrain\""), std::string::npos);

    World restored;
    ASSERT_TRUE(Aether::Scene::Serialization::SceneSerializer::LoadFromString(
        restored, nullptr, json, error)) << error;
    const TerrainComponent* copy =
        restored.GetComponent<TerrainComponent>(entity.GetId());
    ASSERT_NE(copy, nullptr);
    EXPECT_EQ(copy->QuantizedHeights, terrain.QuantizedHeights);
    EXPECT_EQ(copy->SplatWeights, terrain.SplatWeights);
    EXPECT_NEAR(copy->HeightAt(64.0f, 96.0f), terrain.HeightAt(64.0f, 96.0f), 1e-5f);

    ASSERT_TRUE(Aether::Scene::Serialization::SceneSerializer::SaveToFile(
        world, nullptr, "TerrainRoundTrip", file, error)) << error;
    World fromFile;
    ASSERT_TRUE(Aether::Scene::Serialization::SceneSerializer::LoadFromFile(
        fromFile, nullptr, file, error)) << error;
    const TerrainComponent* fileCopy =
        fromFile.GetComponent<TerrainComponent>(entity.GetId());
    ASSERT_NE(fileCopy, nullptr);
    EXPECT_EQ(fileCopy->QuantizedHeights, terrain.QuantizedHeights);
}

TEST(Stage12TerrainTests, ProceduralGenerationIsDeterministic)
{
    TerrainComponent a;
    TerrainComponent b;
    a.GenerateProcedural(17, 128.0f, 9.0f);
    b.GenerateProcedural(17, 128.0f, 9.0f);
    EXPECT_EQ(a.QuantizedHeights, b.QuantizedHeights);
    EXPECT_EQ(a.SplatWeights, b.SplatWeights);

    float weights[4] = {};
    a.LayerAt(64.0f, 64.0f, weights, 4);
    EXPECT_NEAR(weights[0] + weights[1] + weights[2] + weights[3], 1.0f, 1e-4f);
    EXPECT_GT(a.MaxHeight, a.MinHeight);
}

} // namespace
