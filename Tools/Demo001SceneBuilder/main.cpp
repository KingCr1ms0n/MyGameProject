// Demo001 M2 deterministic countryside manor scene generator.
//
// Builds a 150m x 150m data-only ECS scene through the real SceneSerializer and
// writes Content/Demo001/Scenes/Demo001Manor.scene.json. Extra pure-data nodes
// ("roads", "waters", "environment") are appended after SaveToFile using the
// engine's JsonValue so the file remains 100% LoadFromFile compatible while
// carrying RoadControlPoint / WaterSystem input for the Demo001 runtime.
//
// Usage:
//   AetherDemo001SceneBuilder [--out=<path>] [--verify] [--help]

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "Scene/Component/AnimationComponent.h"
#include "Scene/Component/AudioListenerComponent.h"
#include "Scene/Component/AudioSourceComponent.h"
#include "Scene/Component/CameraComponent.h"
#include "Scene/Component/CharacterComponent.h"
#include "Scene/Component/InteractionComponent.h"
#include "Scene/Component/LightComponent.h"
#include "Scene/Component/MeshRendererComponent.h"
#include "Scene/Component/PhysicsComponent.h"
#include "Scene/Component/TerrainComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/Serialization/Json.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"

namespace
{

using namespace Aether;
using namespace Aether::Scene;
using namespace Aether::Math;
using Json = Serialization::JsonValue;

constexpr float kWorldSpan = 150.0f;
constexpr uint32_t kTerrainResolution = 129u;
constexpr float kTerrainMinHeight = -3.0f;
constexpr float kTerrainMaxHeight = 8.0f;
constexpr float kWaterLevel = -1.05f;
constexpr float kCreekBaseZ = 42.0f;
constexpr float kHouseX = 0.0f;
constexpr float kHouseZ = -14.0f;
constexpr float kPi = 3.14159265358979323846f;

struct RoadPoint
{
    float X;
    float Z;
    float Width;
    float ShoulderWidth;
    float BankAngle;
    float SurfaceType; // 2 = dirt road
};

// Eight control points from the southern estate entrance, across the creek,
// to the front courtyard of the manor house.
const std::vector<RoadPoint> kRoadPoints = {
    { 10.0f, 72.0f, 5.4f, 1.3f, 0.0f,  2.0f },
    {  8.0f, 63.0f, 5.2f, 1.2f, 0.02f, 2.0f },
    {  4.0f, 54.0f, 5.0f, 1.2f, 0.0f,  2.0f },
    {  0.0f, 42.0f, 4.8f, 1.2f, 0.0f,  2.0f },
    { -4.0f, 32.0f, 4.8f, 1.2f, -0.02f, 2.0f },
    { -1.0f, 24.0f, 5.0f, 1.2f, 0.0f,  2.0f },
    {  3.0f, 16.0f, 5.4f, 1.3f, 0.0f,  2.0f },
    {  0.0f,  6.0f, 6.0f, 1.4f, 0.0f,  2.0f },
};

float Clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }

float SmoothStep(float a, float b, float x) noexcept
{
    const float t = Clamp01((x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}

float CreekCenterZ(float x) noexcept
{
    return kCreekBaseZ + 5.0f * std::sin(x * 0.045f) + 2.0f * std::cos(x * 0.09f);
}

float DistanceToSegment(float x, float z, float ax, float az, float bx, float bz) noexcept
{
    const float vx = bx - ax;
    const float vz = bz - az;
    const float denom = std::max(1e-6f, vx * vx + vz * vz);
    const float t = Clamp01(((x - ax) * vx + (z - az) * vz) / denom);
    return std::hypot(x - (ax + vx * t), z - (az + vz * t));
}

float DistanceToRoad(float x, float z) noexcept
{
    float best = 1e9f;
    for (std::size_t i = 0; i + 1 < kRoadPoints.size(); ++i)
    {
        best = std::min(best, DistanceToSegment(
            x, z, kRoadPoints[i].X, kRoadPoints[i].Z,
            kRoadPoints[i + 1].X, kRoadPoints[i + 1].Z));
    }
    return best;
}

// Deterministic manor estate heightfield: flat house plateau, flat meadow on
// both sides of the dirt road, creek valley near z=42 and a dry road embankment
// where the approach crosses the stream.
float ManorHeight(float x, float z) noexcept
{
    const float creekDist = std::abs(z - CreekCenterZ(x));
    const float creekMask = std::exp(-(creekDist * creekDist) / (2.0f * 6.5f * 6.5f));
    // M7-01: low-frequency rolling hills add relief across the meadow while
    // damping near the creek bed so the water depth stays consistent.
    const float hills = (0.55f * std::sin(x * 0.032f + 0.7f) * std::cos(z * 0.028f - 0.4f) +
                         0.18f * std::sin(x * 0.085f - z * 0.072f)) *
                        (1.0f - 0.75f * creekMask);
    const float rolling =
        0.42f * std::sin(x * 0.045f) * std::cos(z * 0.040f) +
        0.22f * std::sin((x + z) * 0.075f) +
        0.14f * std::cos(x * 0.11f - z * 0.06f) + hills;

    const float houseDist = std::hypot(x - kHouseX, z - kHouseZ);
    const float plateau = 1.0f - SmoothStep(14.0f, 26.0f, houseDist);
    float h = rolling * (1.0f - 0.88f * plateau) + 0.70f * plateau;

    h -= 2.40f * std::exp(-(creekDist * creekDist) / (2.0f * 3.6f * 3.6f));

    // Raise the road corridor slightly where it crosses the creek valley so the
    // dirt track remains above the water surface (natural causeway / ford).
    const float roadDist = DistanceToRoad(x, z);
    const float crossingMask = std::exp(-(creekDist * creekDist) / (2.0f * 7.0f * 7.0f));
    h += 2.20f * crossingMask * std::exp(-(roadDist * roadDist) / (2.0f * 3.4f * 3.4f));

    // Soften the terrain directly under the road ribbon for clean conformance.
    const float roadBlend = 1.0f - SmoothStep(2.0f, 6.0f, roadDist);
    h = h * (1.0f - 0.35f * roadBlend) + 0.35f * roadBlend * (0.25f * rolling + 0.20f);

    return std::clamp(h, kTerrainMinHeight + 0.02f, kTerrainMaxHeight - 0.02f);
}

// 4 splat layers: 0 = meadow grass, 1 = dirt road, 2 = creek bank, 3 = forest floor.
void ManorLayers(float x, float z, float weights[4]) noexcept
{
    const float roadDist = DistanceToRoad(x, z);
    const float creekDist = std::abs(z - CreekCenterZ(x));

    // M7-04: irregular dirt edge mirrored by the world-aligned road ribbon.
    const float roadNoise = 0.45f * std::sin(x * 0.43f + z * 0.31f) +
                            0.28f * std::sin(x * 0.91f - z * 0.67f);
    const float road = 1.0f - SmoothStep(2.1f, 4.3f, roadDist + roadNoise);
    // M7-01: pebbly creek bank plus scattered stone patches in the meadow.
    const float stonePatch = SmoothStep(0.62f, 0.88f,
        0.5f + 0.5f * std::sin(x * 0.19f + 1.3f) * std::cos(z * 0.17f - 0.6f));
    const float bank = ((1.0f - SmoothStep(3.0f, 10.5f, creekDist)) +
                        stonePatch * 0.18f) * (1.0f - road);
    const float edge = SmoothStep(44.0f, 70.0f, std::max(std::abs(x), std::abs(z)));
    const float forest = edge * 0.85f * (1.0f - road) * (1.0f - bank);
    const float grass = std::max(0.04f, 1.0f - road - bank - forest);

    float sum = road + bank + forest + grass;
    weights[0] = grass / sum;
    weights[1] = road / sum;
    weights[2] = bank / sum;
    weights[3] = forest / sum;
}

TerrainComponent BuildManorTerrain()
{
    TerrainComponent terrain;
    terrain.Resolution = kTerrainResolution;
    terrain.WorldSize = kWorldSpan;
    terrain.Origin = Vector3(-0.5f * kWorldSpan, 0.0f, -0.5f * kWorldSpan);
    terrain.MinHeight = kTerrainMinHeight;
    terrain.MaxHeight = kTerrainMaxHeight;

    const std::size_t count =
        static_cast<std::size_t>(kTerrainResolution) * kTerrainResolution;
    terrain.QuantizedHeights.resize(count);
    terrain.SplatWeights.resize(count * TerrainComponent::kLayerCount);
    const float step = terrain.Spacing();
    const float range = terrain.MaxHeight - terrain.MinHeight;
    for (uint32_t z = 0; z < kTerrainResolution; ++z)
    {
        for (uint32_t x = 0; x < kTerrainResolution; ++x)
        {
            const float wx = terrain.Origin.X + static_cast<float>(x) * step;
            const float wz = terrain.Origin.Z + static_cast<float>(z) * step;
            const float h = ManorHeight(wx, wz);
            const float normalized = Clamp01((h - terrain.MinHeight) / range);
            const std::size_t index = static_cast<std::size_t>(z) * kTerrainResolution + x;
            terrain.QuantizedHeights[index] =
                static_cast<uint16_t>(std::lround(normalized * 65535.0f));
            float weights[TerrainComponent::kLayerCount]{};
            ManorLayers(wx, wz, weights);
            uint32_t sum = 0u;
            uint32_t largest = 0u;
            for (uint32_t layer = 0; layer < TerrainComponent::kLayerCount; ++layer)
            {
                const auto byte = static_cast<uint8_t>(
                    std::lround(weights[layer] * 255.0f));
                terrain.SplatWeights[index * TerrainComponent::kLayerCount + layer] = byte;
                sum += byte;
                if (weights[layer] > weights[largest]) largest = layer;
            }
            auto* row = terrain.SplatWeights.data() +
                index * TerrainComponent::kLayerCount;
            if (sum == 0u) row[largest] = 255u;
            else row[largest] = static_cast<uint8_t>(
                std::clamp(static_cast<int32_t>(row[largest]) +
                    static_cast<int32_t>(255u - sum), 0, 255));
        }
    }
    return terrain;
}

Entity AddEntity(World& world, std::string name, const Vector3& position,
    EntityId parent = EntityId{}, const Vector3& rotation = Vector3::Zero(),
    const Vector3& scale = Vector3::One())
{
    Entity entity = world.CreateEntity(std::move(name));
    auto& transform = world.AddComponent<TransformComponent>(entity.GetId());
    transform.Position = position;
    transform.Rotation = rotation;
    transform.Scale = scale;
    transform.Parent = parent;
    transform.RefreshLocal();
    return entity;
}

MeshRendererComponent MakeMesh(const char* stem, bool castShadow = true)
{
    MeshRendererComponent mesh;
    const std::string path = std::string("demo001/models/") + stem + ".gltf#0.0";
    mesh.MeshAsset = Resource::AssetId::FromPath(Resource::AssetType::Mesh, path);
    mesh.MaterialAsset = Resource::AssetId::FromPath(
        Resource::AssetType::Material, std::string("materials/") + stem + "_0.json");
    mesh.Visible = true;
    mesh.CastShadow = castShadow;
    mesh.ReceiveShadow = true;
    return mesh;
}

PhysicsComponent MakeStaticBox(const Vector3& halfExtents)
{
    PhysicsComponent physics;
    physics.Shape = PhysicsComponent::ShapeType::Box;
    physics.Motion = PhysicsComponent::MotionType::Static;
    physics.HalfExtents = halfExtents;
    physics.Friction = 0.7f;
    physics.Enabled = true;
    physics.Layer = 0u;
    return physics;
}

Json Vec3Json(const Vector3& v)
{
    Json a = Json::Array();
    a.PushBack(Json(static_cast<double>(v.X)));
    a.PushBack(Json(static_cast<double>(v.Y)));
    a.PushBack(Json(static_cast<double>(v.Z)));
    return a;
}

void AppendMaterialAsset(Json& root, const char* stem, const char* nodeName,
    const std::vector<double>& baseColor, double metallic, double roughness,
    bool doubleSided)
{
    Json& assets = root["assets"];
    const std::string matPath = std::string("materials/") + stem + "_0.json";
    Json mat = Json::Object();
    mat["name"] = Json(std::string(stem) + "PBR");
    mat["baseColor"] = Json::Array();
    for (double c : baseColor) mat["baseColor"].PushBack(Json(c));
    mat["metallic"] = Json(metallic);
    mat["roughness"] = Json(roughness);
    mat["emissive"] = Json::Array();
    mat["emissive"].PushBack(Json(0.0));
    mat["emissive"].PushBack(Json(0.0));
    mat["emissive"].PushBack(Json(0.0));
    mat["doubleSided"] = Json(doubleSided);
    mat["baseColorTexture"] =
        Json(std::string("embedded://") + nodeName + "/0");
    mat["normalTexture"] = Json("");
    mat["metallicRoughnessTexture"] = Json("");

    Json entry = Json::Object();
    entry["type"] = Json("Material");
    entry["path"] = Json(matPath);
    entry["origin"] = Json("Runtime");
    entry["material"] = std::move(mat);
    assets.PushBack(std::move(entry));

    Json meshEntry = Json::Object();
    meshEntry["type"] = Json("Mesh");
    meshEntry["path"] = Json(std::string("demo001/models/") + stem + ".gltf#0.0");
    meshEntry["origin"] = Json("Source");
    assets.PushBack(std::move(meshEntry));
}

bool BuildDemo001Scene(World& world)
{
    const TerrainComponent terrain = BuildManorTerrain();
    if (!terrain.IsValid()) return false;

    const Entity root = AddEntity(world, "Demo001Root", Vector3::Zero());
    const Entity terrainEntity = AddEntity(world, "Terrain_Manor150x150",
        Vector3::Zero(), root.GetId());
    world.AddComponent<TerrainComponent>(terrainEntity.GetId()) = terrain;

    // Static renderable 150m x 150m terrain mesh generated from the exact
    // quantized heights and 4-layer splat weights above, covering [-75,75]^2.
    // Collision stays with TerrainHeightfield::BuildCollisionMesh.
    const Entity terrainSurface = AddEntity(world, "TerrainSurface",
        Vector3::Zero(), root.GetId());
    auto& terrainMesh = world.AddComponent<MeshRendererComponent>(terrainSurface.GetId());
    terrainMesh = MakeMesh("terrain_150m", false);
    terrainMesh.ReceiveShadow = true;

    // --- Manor house (reuses Content/Models/ManorEstate.gltf) ---
    const float houseY = terrain.HeightAt(kHouseX, kHouseZ);
    const Entity house = AddEntity(world, "ManorHouse",
        Vector3(kHouseX, houseY, kHouseZ), root.GetId());
    world.AddComponent<PhysicsComponent>(house.GetId()) =
        MakeStaticBox({ 12.6f, 5.5f, 6.5f });
    static const char* kManorParts[6] = {
        "Stone_Stone", "Roof_Roof", "Trim_Trim",
        "Wood_Wood", "Glass_Glass", "LanternGlow_LanternGlow"
    };
    for (uint32_t i = 0; i < 6u; ++i)
    {
        Entity part = AddEntity(world, std::string("ManorHouse_") + kManorParts[i],
            Vector3::Zero(), house.GetId());
        auto& mesh = world.AddComponent<MeshRendererComponent>(part.GetId());
        mesh.MeshAsset = Resource::AssetId::FromPath(
            Resource::AssetType::Mesh,
            "models/manorestate.gltf#" + std::to_string(i) + ".0");
        mesh.MaterialAsset = Resource::AssetId::FromPath(
            Resource::AssetType::Material,
            "materials/manorestate_" + std::to_string(i) + ".json");
        mesh.Visible = true;
        mesh.CastShadow = i != 4u;
        mesh.ReceiveShadow = true;
    }

    // --- Creek water surface anchor (M7-03: static ribbon hidden, the
    //     WaterSystem / WaterRenderer dynamic surface now renders the creek) ---
    const Entity creek = AddEntity(world, "CreekWaterSurface",
        Vector3(0.0f, kWaterLevel, kCreekBaseZ), root.GetId());
    auto& creekMesh = world.AddComponent<MeshRendererComponent>(creek.GetId());
    creekMesh = MakeMesh("creeksurface", false);
    creekMesh.Visible = false;

    // Static renderable dirt road ribbon conforming to the same heightfield.
    const Entity roadSurface = AddEntity(world, "DirtRoadSurface",
        Vector3::Zero(), root.GetId());
    auto& roadMesh = world.AddComponent<MeshRendererComponent>(roadSurface.GetId());
    roadMesh = MakeMesh("dirtroad", false);
    roadMesh.ReceiveShadow = true;

    // --- Eight RoadControlPoint entities + pure-data spline description ---
    for (uint32_t i = 0; i < kRoadPoints.size(); ++i)
    {
        const RoadPoint& p = kRoadPoints[i];
        const Vector3 pos(p.X, terrain.HeightAt(p.X, p.Z) + 0.05f, p.Z);
        AddEntity(world, "RoadControlPoint_" + std::to_string(i),
            pos, root.GetId());
    }

    // --- Trees: 16 oak / pine around the house, road and outer meadow ---
    struct Placement { float X, Z, Yaw, Scale; bool Pine; };
    const std::vector<Placement> trees = {
        { -24.0f, -22.0f, 0.2f, 1.10f, false }, { -20.0f,  -8.0f, 1.1f, 1.05f, true  },
        { -27.0f,   6.0f, 2.0f, 1.18f, false }, { -18.0f,  20.0f, 0.7f, 0.96f, false },
        { -30.0f,  26.0f, 2.4f, 1.08f, true  }, { -14.0f,  33.0f, 1.5f, 0.92f, true  },
        {  20.0f, -22.0f, 0.9f, 1.12f, true  }, {  26.0f,  -8.0f, 2.1f, 1.04f, false },
        {  30.0f,   8.0f, 0.4f, 1.20f, false }, {  18.0f,  24.0f, 1.8f, 0.98f, false },
        {  28.0f,  34.0f, 2.7f, 1.14f, true  }, { -36.0f, -14.0f, 1.2f, 1.22f, false },
        {  36.0f, -18.0f, 0.5f, 1.00f, true  }, { -38.0f,  56.0f, 2.2f, 1.06f, true  },
        {  37.0f,  54.0f, 1.3f, 1.15f, false }, {  22.0f,  62.0f, 0.8f, 1.02f, true  },
    };
    for (uint32_t i = 0; i < trees.size(); ++i)
    {
        const Placement& p = trees[i];
        const char* stem = p.Pine ? "tree_pine" : "tree_oak";
        Entity tree = AddEntity(world,
            std::string("Tree_") + (p.Pine ? "Pine_" : "Oak_") +
                (i < 10u ? "0" : "") + std::to_string(i),
            Vector3(p.X, terrain.HeightAt(p.X, p.Z), p.Z), root.GetId(),
            Vector3(0.0f, p.Yaw, 0.0f), Vector3(p.Scale, p.Scale, p.Scale));
        world.AddComponent<MeshRendererComponent>(tree.GetId()) = MakeMesh(stem);
    }

    // --- 12 shrubs framing the house front and both sides of the road ---
    const std::vector<Placement> shrubs = {
        { -16.0f,  2.0f, 0.2f, 1.05f, false }, {  16.0f,  2.0f, 1.4f, 1.10f, false },
        { -14.0f, 11.0f, 2.1f, 0.92f, false }, {  13.0f, 11.0f, 0.9f, 1.00f, false },
        { -20.0f, 14.0f, 1.7f, 1.15f, false }, {  20.0f, 15.0f, 0.5f, 0.95f, false },
        {  -7.0f, 27.0f, 2.6f, 1.00f, false }, {   8.0f, 27.0f, 0.3f, 1.08f, false },
        { -11.0f, 47.0f, 1.1f, 1.12f, false }, {  11.0f, 49.0f, 2.0f, 0.98f, false },
        { -24.0f, 58.0f, 0.8f, 1.04f, false }, {  24.0f, 58.0f, 1.9f, 1.10f, false },
    };
    for (uint32_t i = 0; i < shrubs.size(); ++i)
    {
        const Placement& p = shrubs[i];
        Entity shrub = AddEntity(world, "Shrub_" + std::to_string(i),
            Vector3(p.X, terrain.HeightAt(p.X, p.Z), p.Z), root.GetId(),
            Vector3(0.0f, p.Yaw, 0.0f), Vector3(p.Scale, p.Scale, p.Scale));
        world.AddComponent<MeshRendererComponent>(shrub.GetId()) = MakeMesh("shrub_round");
    }

    // --- 24 flower clusters scattered on the grass beside the dirt road ---
    const std::vector<Placement> flowers = {
        { -5.0f, 10.0f, 0.1f, 1.0f, false }, {  6.0f, 10.0f, 0.8f, 1.2f, false },
        {-12.0f,  8.0f, 1.5f, 1.1f, false }, { 12.0f,  9.0f, 2.2f, 0.9f, false },
        { -6.0f, 19.0f, 0.5f, 1.1f, false }, {  9.0f, 21.0f, 1.2f, 1.0f, false },
        {-10.0f, 24.0f, 2.0f, 1.2f, false }, {  7.0f, 26.0f, 0.4f, 0.9f, false },
        { -9.0f, 31.0f, 1.7f, 1.0f, false }, {  5.0f, 32.0f, 2.5f, 1.1f, false },
        {-13.0f, 35.0f, 0.9f, 1.2f, false }, {  9.0f, 36.0f, 1.9f, 0.9f, false },
        { -7.0f, 47.0f, 0.3f, 1.1f, false }, {  8.0f, 48.0f, 1.4f, 1.0f, false },
        {-12.0f, 52.0f, 2.1f, 0.9f, false }, { 12.0f, 53.0f, 0.6f, 1.2f, false },
        {  2.0f, 58.0f, 1.1f, 1.0f, false }, { 16.0f, 60.0f, 2.4f, 1.1f, false },
        { -4.0f, 64.0f, 0.7f, 1.2f, false }, { 14.0f, 66.0f, 1.6f, 0.9f, false },
        {-17.0f, -4.0f, 1.0f, 1.1f, false }, { 17.0f, -4.0f, 2.0f, 1.0f, false },
        {-15.0f,  4.0f, 0.4f, 0.9f, false }, { 15.0f,  5.0f, 1.3f, 1.2f, false },
    };
    for (uint32_t i = 0; i < flowers.size(); ++i)
    {
        const Placement& p = flowers[i];
        Entity flower = AddEntity(world, "Flower_" + std::to_string(i),
            Vector3(p.X, terrain.HeightAt(p.X, p.Z), p.Z), root.GetId(),
            Vector3(0.0f, p.Yaw, 0.0f), Vector3(p.Scale, p.Scale, p.Scale));
        world.AddComponent<MeshRendererComponent>(flower.GetId()) =
            MakeMesh("flower_cluster", false);
    }

    // --- Outdoor dining table + 4 chairs on the front lawn (static physics) ---
    const float tableX = -9.0f;
    const float tableZ = 7.0f;
    const float tableY = terrain.HeightAt(tableX, tableZ);
    // Mesh entities sit exactly on the terrain (glTF base at y=0); static
    // colliders use separate entities so their box center never lifts the mesh.
    const Entity table = AddEntity(world, "DiningTable",
        Vector3(tableX, tableY, tableZ), root.GetId(),
        Vector3(0.0f, 0.18f, 0.0f));
    world.AddComponent<MeshRendererComponent>(table.GetId()) = MakeMesh("diningtable");
    const Entity tableCollider = AddEntity(world, "DiningTableCollider",
        Vector3(tableX, tableY + 0.38f, tableZ), root.GetId(),
        Vector3(0.0f, 0.18f, 0.0f));
    world.AddComponent<PhysicsComponent>(tableCollider.GetId()) =
        MakeStaticBox({ 0.95f, 0.38f, 0.55f });

    struct ChairPlacement { float DX, DZ, Yaw; };
    const ChairPlacement chairs[4] = {
        {  0.0f, -0.98f, 0.0f },
        {  0.0f,  0.98f, kPi },
        { -1.38f, 0.0f, kPi * 0.5f },
        {  1.38f, 0.0f, -kPi * 0.5f },
    };
    for (uint32_t i = 0; i < 4u; ++i)
    {
        const float cx = tableX + chairs[i].DX;
        const float cz = tableZ + chairs[i].DZ;
        const float cy = terrain.HeightAt(cx, cz);
        const float yaw = chairs[i].Yaw + 0.18f;
        const Entity chair = AddEntity(world,
            "DiningChair_" + std::to_string(i),
            Vector3(cx, cy, cz), root.GetId(),
            Vector3(0.0f, yaw, 0.0f));
        world.AddComponent<MeshRendererComponent>(chair.GetId()) = MakeMesh("diningchair");
        const Entity collider = AddEntity(world,
            "DiningChairCollider_" + std::to_string(i),
            Vector3(cx, cy + 0.45f, cz), root.GetId(),
            Vector3(0.0f, yaw, 0.0f));
        world.AddComponent<PhysicsComponent>(collider.GetId()) =
            MakeStaticBox({ 0.25f, 0.45f, 0.25f });
    }

    // Second complete outdoor dining set on the front lawn beside the road.
    const float setX = 11.0f;
    const float setZ = 10.0f;
    const float setY = terrain.HeightAt(setX, setZ);
    const Entity outdoorSet = AddEntity(world, "OutdoorDiningSet",
        Vector3(setX, setY, setZ), root.GetId(),
        Vector3(0.0f, -0.35f, 0.0f));
    world.AddComponent<MeshRendererComponent>(outdoorSet.GetId()) =
        MakeMesh("diningset");
    const Entity setCollider = AddEntity(world, "OutdoorDiningSetCollider",
        Vector3(setX, setY + 0.40f, setZ), root.GetId(),
        Vector3(0.0f, -0.35f, 0.0f));
    world.AddComponent<PhysicsComponent>(setCollider.GetId()) =
        MakeStaticBox({ 1.70f, 0.40f, 1.30f });

    // --- M7-05: manor estate courtyard details ---
    // Eleven 4 m oak fence sections framing the front courtyard while leaving
    // the dirt-road approach open between x=-4 and x=8 at z=14.
    struct DetailPlacement { float X, Z, Yaw, Scale; };
    const std::vector<DetailPlacement> fences = {
        { -14.0f,  0.0f, kPi * 0.5f, 1.0f }, { -14.0f,  4.0f, kPi * 0.5f, 1.0f },
        { -14.0f,  8.0f, kPi * 0.5f, 1.0f }, { -14.0f, 12.0f, kPi * 0.5f, 1.0f },
        {  14.0f,  0.0f, kPi * 0.5f, 1.0f }, {  14.0f,  4.0f, kPi * 0.5f, 1.0f },
        {  14.0f,  8.0f, kPi * 0.5f, 1.0f }, {  14.0f, 12.0f, kPi * 0.5f, 1.0f },
        { -10.0f, 14.0f, 0.0f,        1.0f }, {  -6.0f, 14.0f, 0.0f,        1.0f },
        {  10.0f, 14.0f, 0.0f,        1.0f },
    };
    for (uint32_t i = 0; i < fences.size(); ++i)
    {
        const DetailPlacement& p = fences[i];
        const Entity fence = AddEntity(world, "ManorFence_" + std::to_string(i),
            Vector3(p.X, terrain.HeightAt(p.X, p.Z) - 0.05f, p.Z), root.GetId(),
            Vector3(0.0f, p.Yaw, 0.0f), Vector3(p.Scale, p.Scale, p.Scale));
        world.AddComponent<MeshRendererComponent>(fence.GetId()) =
            MakeMesh("manorfence");
    }

    auto addDetail = [&](const char* name, const char* stem,
        float x, float z, float yaw, float scale,
        const Vector3& halfExtents = Vector3::Zero(),
        float yOffset = 0.0f)
    {
        const Entity e = AddEntity(world, name,
            Vector3(x, terrain.HeightAt(x, z) + yOffset, z), root.GetId(),
            Vector3(0.0f, yaw, 0.0f), Vector3(scale, scale, scale));
        world.AddComponent<MeshRendererComponent>(e.GetId()) = MakeMesh(stem);
        if (halfExtents.X > 0.0f)
        {
            const Entity collider = AddEntity(world,
                std::string(name) + "Collider",
                Vector3(x, terrain.HeightAt(x, z) + yOffset + halfExtents.Y, z),
                root.GetId(), Vector3(0.0f, yaw, 0.0f));
            world.AddComponent<PhysicsComponent>(collider.GetId()) =
                MakeStaticBox(halfExtents);
        }
    };

    addDetail("StoneWell", "stonewell", -11.5f, 4.5f, 0.35f, 1.0f,
        { 1.05f, 0.60f, 1.05f });
    addDetail("FirewoodStack", "firewoodstack", -7.6f, -15.2f, 0.0f, 1.0f,
        { 0.90f, 0.40f, 0.44f });
    addDetail("WoodenBench_Courtyard", "woodenbench", 11.5f, 4.5f,
        -kPi * 0.5f, 1.0f, { 0.28f, 0.48f, 0.85f });
    addDetail("WoodenBench_Creek", "woodenbench", 14.0f, 38.5f, 0.0f, 1.0f,
        { 0.85f, 0.48f, 0.28f });
    addDetail("StonePlanter_Left", "stoneplanter", -3.8f, -9.4f, 0.0f, 1.0f,
        { 0.70f, 0.30f, 0.35f });
    addDetail("StonePlanter_Right", "stoneplanter", 3.8f, -9.4f, 0.0f, 1.0f,
        { 0.70f, 0.30f, 0.35f });

    const std::vector<DetailPlacement> lanterns = {
        { -4.8f, 14.2f, 0.0f, 1.0f }, {  8.8f, 14.2f, 0.0f, 1.0f },
        { -5.2f, -6.6f, 0.0f, 1.0f }, {  5.2f, -6.6f, 0.0f, 1.0f },
    };
    for (uint32_t i = 0; i < lanterns.size(); ++i)
    {
        const DetailPlacement& p = lanterns[i];
        addDetail(("LanternPost_" + std::to_string(i)).c_str(), "lanternpost",
            p.X, p.Z, p.Yaw, p.Scale, { 0.24f, 1.45f, 0.24f });
    }

    // --- M7-05 completion: oak barrels, potted flowers, cottage garden beds and
    // table food / tableware. Eight new visible meshes keep RenderItem at 96,
    // inside the Demo001 architecture budget (<= 96 ordinary items). ---
    addDetail("WoodenBarrel_Well", "woodenbarrel", -9.8f, 2.6f, 0.20f, 1.0f,
        { 0.36f, 0.48f, 0.36f });
    addDetail("WoodenBarrel_Porch", "woodenbarrel", 4.8f, -6.0f, -0.30f, 0.95f,
        { 0.34f, 0.46f, 0.34f });
    addDetail("FlowerPot_Left", "flowerpot", -2.8f, -6.2f, 0.0f, 1.0f,
        { 0.22f, 0.30f, 0.22f });
    addDetail("FlowerPot_Right", "flowerpot", 2.8f, -6.2f, 0.0f, 1.0f,
        { 0.22f, 0.30f, 0.22f });
    addDetail("GardenBed_Left", "gardenbed", -8.5f, -5.2f, 0.0f, 1.0f,
        { 1.30f, 0.18f, 0.60f });
    addDetail("GardenBed_Right", "gardenbed", 8.5f, -5.2f, 0.0f, 1.0f,
        { 1.30f, 0.18f, 0.60f });
    addDetail("TablewareSet_DiningTable", "tablewareset",
        -9.0f, 7.0f, 0.18f, 1.0f, Vector3::Zero(), 0.768f);
    addDetail("TablewareSet_Outdoor", "tablewareset",
        11.0f, 10.0f, -0.35f, 1.0f, Vector3::Zero(), 0.768f);

    // --- Third-person player spawn at (6, h, 18), looking toward the house ---
    const float spawnX = 6.0f;
    const float spawnZ = 18.0f;
    const Entity player = AddEntity(world, "PlayerCharacter",
        Vector3(spawnX, terrain.HeightAt(spawnX, spawnZ), spawnZ), root.GetId(),
        Vector3(0.0f, kPi, 0.0f));
    auto& character = world.AddComponent<CharacterComponent>(player.GetId());
    character.Mode = CharacterComponent::ControlMode::Character;
    character.Radius = 0.35f;
    character.HalfHeight = 0.85f;
    character.WalkSpeed = 3.5f;
    character.RunSpeed = 7.0f;
    character.JumpSpeed = 5.5f;
    character.EyeHeight = 1.55f;
    character.CameraDistance = 4.2f;
    character.WaterLevel = kWaterLevel;
    character.State = CharacterComponent::MovementState::Idle;
    character.Enabled = true;

    world.AddComponent<MeshRendererComponent>(player.GetId()) = MakeMesh("character");
    auto& animation = world.AddComponent<AnimationComponent>(player.GetId());
    animation.SkeletonPath = "demo001/models/character.gltf#skeleton.0";
    animation.ClipPaths = {
        "demo001/models/character.gltf#clip.0", // Idle
        "demo001/models/character.gltf#clip.1", // Walk
        "demo001/models/character.gltf#clip.2", // Run
        "demo001/models/character.gltf#clip.3", // Jump
        "demo001/models/character.gltf#clip.4", // TurnLeft
        "demo001/models/character.gltf#clip.5", // TurnRight
        "demo001/models/character.gltf#clip.6", // Stop
        "demo001/models/character.gltf#clip.7", // Swim
        "demo001/models/character.gltf#clip.8", // Interact (upper-body overlay)
        "demo001/models/character.gltf#clip.9"  // Hit
    };
    animation.InitialClip = 0;
    animation.Speed = 1.0f;
    animation.Loop = true;
    animation.AutoPlay = true;
    animation.Enabled = true;

    // --- 10:00 AM directional sun: toward-sun {0.5000, 0.6634, -0.5567} ---
    // Local +Z rotated by Euler (0.725372, -0.731818, 0) yields the light
    // travel direction {-0.5, -0.6634, 0.5567}.
    const Entity sun = AddEntity(world, "SunLight", Vector3::Zero(), root.GetId(),
        Vector3(0.725372f, -0.731818f, 0.0f));
    auto& light = world.AddComponent<LightComponent>(sun.GetId());
    light.LightType = LightComponent::Type::Directional;
    light.Color = Vector3(2.0f, 1.75f, 1.40f);
    light.Intensity = 1.0f;
    light.CastShadow = true;

    const Entity ambient = AddEntity(world, "SkyAmbientFill", Vector3::Zero(), root.GetId(),
        Vector3(0.45f, 0.0f, 0.0f));
    auto& ambientLight = world.AddComponent<LightComponent>(ambient.GetId());
    ambientLight.LightType = LightComponent::Type::Directional;
    ambientLight.Color = Vector3(0.42f, 0.52f, 0.66f);
    ambientLight.Intensity = 0.35f;
    ambientLight.CastShadow = false;

    const Entity camera = AddEntity(world, "MainCamera",
        Vector3(spawnX, terrain.HeightAt(spawnX, spawnZ) + 2.6f, spawnZ + 4.0f),
        root.GetId(), Vector3(-0.14f, kPi, 0.0f));
    auto& cameraComponent = world.AddComponent<CameraComponent>(camera.GetId());
    cameraComponent.Active = true;
    cameraComponent.FieldOfViewY = 60.0f * kPi / 180.0f;
    world.AddComponent<AudioListenerComponent>(camera.GetId()).Active = true;

    auto addAudio = [&](const char* name, const Vector3& pos, const char* path,
        float volume, float minDist, float maxDist)
    {
        Entity e = AddEntity(world, name, pos, root.GetId());
        auto& audio = world.AddComponent<AudioSourceComponent>(e.GetId());
        audio.AudioPath = path;
        audio.Volume = volume;
        audio.MinDistance = minDist;
        audio.MaxDistance = maxDist;
        audio.Loop = true;
        audio.AutoPlay = true;
        audio.Spatialization = true;
        audio.Enabled = true;
    };
    addAudio("AmbientWind", Vector3(0.0f, 4.0f, -8.0f),
        "audio/manorwind.wav", 0.22f, 6.0f, 60.0f);
    addAudio("MeadowBirds", Vector3(-16.0f, 4.5f, 12.0f),
        "audio/manorbirds.wav", 0.30f, 2.0f, 40.0f);
    addAudio("CreekWater", Vector3(-18.0f, kWaterLevel + 0.4f, CreekCenterZ(-18.0f)),
        "audio/manorcreek.wav", 0.36f, 2.0f, 28.0f);
    addAudio("CreekWaterEast", Vector3(24.0f, kWaterLevel + 0.4f, CreekCenterZ(24.0f)),
        "audio/manorcreek.wav", 0.32f, 2.0f, 26.0f);

    // M7-02 / M7-03: grass tufts, wildflowers and creek stones are scattered
    // and GPU-instanced by World::VegetationSystem in the Demo001 runtime,
    // keeping this scene under the RenderItem budget.

    // --- M8-03: interactive manor front door + harvest / drink / inspect nodes ---
    // Centered on the manor entrance axis; the full oak leaf stays visible.
    const float doorX = kHouseX - 0.8f;
    // ManorEstate Stone facade ends at local z=5.7; place the hinged door just
    // outside the wall so the full oak leaf is visible and rotatable.
    const float doorZ = kHouseZ + 5.82f;
    const Entity frontDoor = AddEntity(world, "ManorFrontDoor",
        Vector3(doorX, terrain.HeightAt(doorX, doorZ) + 0.02f, doorZ),
        root.GetId());
    world.AddComponent<MeshRendererComponent>(frontDoor.GetId()) =
        MakeMesh("manordoor", true);
    InteractionComponent doorInteraction;
    doorInteraction.Kind = InteractionKind::ToggleDoor;
    doorInteraction.MaxDistance = 3.8f;
    doorInteraction.Prompt = "E: 开关庄园正门";
    doorInteraction.Payload = "ManorFrontDoor";
    world.AddComponent<InteractionComponent>(frontDoor.GetId(), doorInteraction);

    auto seedInteraction = [&](const char* name, InteractionKind kind,
        const char* prompt, const char* payload, float maxDistance, float cooldown = 0.0f)
    {
        const auto entity = world.FindEntityByName(name);
        if (!entity || !world.IsAlive(entity.GetId())) return;
        InteractionComponent interaction;
        interaction.Kind = kind;
        interaction.MaxDistance = maxDistance;
        interaction.Prompt = prompt;
        interaction.Payload = payload;
        interaction.CooldownSeconds = 0.0f;
        interaction.CooldownDuration = cooldown;
        world.AddComponent<InteractionComponent>(entity.GetId(), interaction);
    };
    seedInteraction("DiningTable", InteractionKind::InspectDiningTable,
        "E: 查看餐桌", "", 4.0f);
    seedInteraction("OutdoorDiningSet", InteractionKind::InspectDiningTable,
        "E: 查看庭院餐桌", "", 4.0f);
    seedInteraction("StoneWell", InteractionKind::InspectDiningTable,
        "E: 查看石井", "", 3.8f);
    seedInteraction("FirewoodStack", InteractionKind::Harvest,
        "E: 取用木柴", "wood", 3.2f, 15.0f);
    seedInteraction("StonePlanter_Left", InteractionKind::Harvest,
        "E: 拾取石块", "stone", 3.0f, 18.0f);
    seedInteraction("StonePlanter_Right", InteractionKind::Harvest,
        "E: 拾取石块", "stone", 3.0f, 18.0f);
    seedInteraction("CreekWater", InteractionKind::DrinkWater,
        "E: 溪边饮水", "", 4.0f);
    seedInteraction("CreekWaterEast", InteractionKind::DrinkWater,
        "E: 溪边饮水", "", 4.0f);
    for (uint32_t i = 0; i < 24u; ++i)
    {
        seedInteraction(("Flower_" + std::to_string(i)).c_str(), InteractionKind::Harvest,
            "E: 采摘药草", "herb", 2.8f, 12.0f);
    }
    for (uint32_t i = 0; i < 12u; ++i)
    {
        seedInteraction(("Shrub_" + std::to_string(i)).c_str(), InteractionKind::Harvest,
            "E: 采摘浆果", "berry", 3.2f, 12.0f);
    }
    for (const char* tree : { "Tree_Oak_00", "Tree_Oak_02", "Tree_Oak_03", "Tree_Oak_07",
                              "Tree_Oak_09", "Tree_Oak_11", "Tree_Oak_14" })
    {
        seedInteraction(tree, InteractionKind::Harvest,
            "E: 采摘苹果", "apple", 3.2f, 20.0f);
    }

    return world.GetEntityCount() >= 80u;
}

// Appends pure-data "assets", "roads", "waters" and "environment" nodes to the
// SceneSerializer output. SceneSerializer::LoadFromFile ignores unknown root
// keys, so the scene remains fully loadable and editable while Demo001 systems
// can consume road control points, water level and ambient/fog settings.
void AugmentSceneJson(const std::filesystem::path& path, std::string& error)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
    {
        error = "Failed to read generated scene: " + path.string();
        return;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    Json root;
    if (!Json::Parse(buffer.str(), root, error)) return;

    // SceneSerializer writes AssetId hashes when no AssetManager is supplied;
    // restore canonical lower-case content paths so the scene is human-readable
    // and matches the ManorEstate.scene.json convention.
    std::unordered_map<std::string, std::string> idToPath;
    auto alias = [&idToPath](Resource::AssetType type, const std::string& assetPath)
    {
        idToPath.emplace(Resource::AssetId::FromPath(type, assetPath).ToString(), assetPath);
    };
    for (uint32_t i = 0; i < 9u; ++i)
    {
        alias(Resource::AssetType::Mesh,
            "models/manorestate.gltf#" + std::to_string(i) + ".0");
        alias(Resource::AssetType::Material,
            "materials/manorestate_" + std::to_string(i) + ".json");
    }
    static const char* kDemoStems[] = {
        "tree_oak", "tree_pine", "shrub_round", "flower_cluster",
        "diningtable", "diningchair", "diningset", "creeksurface",
        "character", "terrain_150m", "dirtroad",
        "grasstuft", "tallgrass", "creekrock",
        "manordoor", "manorfence", "lanternpost", "stonewell",
        "woodenbench", "firewoodstack", "stoneplanter",
        "woodenbarrel", "flowerpot", "gardenbed", "tablewareset"
    };
    for (const char* stem : kDemoStems)
    {
        alias(Resource::AssetType::Mesh,
            std::string("demo001/models/") + stem + ".gltf#0.0");
        alias(Resource::AssetType::Material,
            std::string("materials/") + stem + "_0.json");
    }
    Json& entities = root["entities"];
    if (entities.IsArray())
    {
        Json canonical = Json::Array();
        for (const Json& item : entities.GetArray())
        {
            Json copy = item;
            if (const Json* meshNode = item.Find("meshRenderer"))
            {
                Json& mutableMesh = copy["meshRenderer"];
                for (const char* key : { "mesh", "material" })
                {
                    if (const Json* field = meshNode->Find(key))
                    {
                        const auto it = idToPath.find(field->AsString());
                        if (it != idToPath.end()) mutableMesh[key] = Json(it->second);
                    }
                }
            }
            canonical.PushBack(std::move(copy));
        }
        entities = std::move(canonical);
    }

    // Material + mesh asset declarations for the Editor asset browser and
    // on-demand glTF material resolution.
    root["assets"] = Json::Array();

    // Reuse the exact material definitions already registered by ManorEstate so
    // the house renders correctly when Demo001Manor is opened standalone.
    struct ExistingManorMat
    {
        const char* Name;
        double Base[4];
        double Metallic;
        double Roughness;
        const char* BaseColorTexture;
        const char* NormalTexture;
        const char* MetallicRoughnessTexture;
    };
    static const ExistingManorMat kManorMats[6] = {
        { "Limestone",    { 0.66, 0.61, 0.52, 1.0 }, 0.0,  0.88,
          "textures/manorstone_basecolor.png", "", "textures/manorstone_metallicroughness.png" },
        { "SlateRoof",    { 0.17, 0.21, 0.27, 1.0 }, 0.02, 0.62,
          "textures/manorroof_basecolor.png", "", "" },
        { "SandstoneTrim",{ 0.80, 0.76, 0.66, 1.0 }, 0.0,  0.65,
          "textures/manortrim_basecolor.png", "", "" },
        { "DarkWood",     { 0.20, 0.11, 0.06, 1.0 }, 0.0,  0.55,
          "textures/manorwood_basecolor.png", "", "" },
        { "WindowGlass",  { 0.06, 0.10, 0.15, 1.0 }, 0.25, 0.08,
          "textures/manorglass_basecolor.png", "", "" },
        { "LanternGlow",  { 1.0, 0.72, 0.36, 1.0 }, 0.0,  0.30,
          "textures/manorlantern_basecolor.png", "", "" },
    };
    for (uint32_t i = 0; i < 6u; ++i)
    {
        const ExistingManorMat& src = kManorMats[i];
        Json mat = Json::Object();
        mat["name"] = Json(src.Name);
        mat["baseColor"] = Json::Array();
        for (double c : src.Base) mat["baseColor"].PushBack(Json(c));
        mat["metallic"] = Json(src.Metallic);
        mat["roughness"] = Json(src.Roughness);
        mat["emissive"] = Json::Array();
        mat["emissive"].PushBack(Json(i == 5u ? 1.0 : 0.0));
        mat["emissive"].PushBack(Json(i == 5u ? 1.0 : 0.0));
        mat["emissive"].PushBack(Json(i == 5u ? 0.769999981 : 0.0));
        mat["doubleSided"] = Json(false);
        mat["baseColorTexture"] = Json(src.BaseColorTexture);
        mat["normalTexture"] = Json(src.NormalTexture);
        mat["metallicRoughnessTexture"] = Json(src.MetallicRoughnessTexture);
        Json entry = Json::Object();
        entry["type"] = Json("Material");
        entry["path"] = Json("materials/manorestate_" + std::to_string(i) + ".json");
        entry["origin"] = Json("Runtime");
        entry["material"] = std::move(mat);
        root["assets"].PushBack(std::move(entry));

        Json meshEntry = Json::Object();
        meshEntry["type"] = Json("Mesh");
        meshEntry["path"] = Json("models/manorestate.gltf#" +
            std::to_string(i) + ".0");
        meshEntry["origin"] = Json("Source");
        root["assets"].PushBack(std::move(meshEntry));
    }
    AppendMaterialAsset(root, "tree_oak", "treeoak",
        { 0.92, 0.98, 0.88, 1.0 }, 0.0, 0.88, true);
    AppendMaterialAsset(root, "tree_pine", "treepine",
        { 0.78, 0.96, 0.82, 1.0 }, 0.0, 0.90, true);
    AppendMaterialAsset(root, "shrub_round", "shrubround",
        { 0.86, 0.98, 0.82, 1.0 }, 0.0, 0.86, true);
    AppendMaterialAsset(root, "flower_cluster", "flowercluster",
        { 1.0, 1.0, 1.0, 1.0 }, 0.0, 0.80, true);
    AppendMaterialAsset(root, "diningtable", "diningtable",
        { 0.95, 0.92, 0.88, 1.0 }, 0.05, 0.66, false);
    AppendMaterialAsset(root, "diningchair", "diningchair",
        { 0.95, 0.92, 0.88, 1.0 }, 0.05, 0.66, false);
    AppendMaterialAsset(root, "diningset", "diningset",
        { 0.95, 0.92, 0.88, 1.0 }, 0.05, 0.66, false);
    AppendMaterialAsset(root, "creeksurface", "creeksurface",
        { 0.62, 0.84, 0.92, 1.0 }, 0.06, 0.20, true);
    AppendMaterialAsset(root, "character", "characterrig",
        { 1.0, 1.0, 1.0, 1.0 }, 0.0, 0.80, false);
    AppendMaterialAsset(root, "terrain_150m", "terrain150m",
        { 1.0, 1.0, 1.0, 1.0 }, 0.0, 0.95, false);
    AppendMaterialAsset(root, "dirtroad", "dirtroad",
        { 1.0, 1.0, 1.0, 1.0 }, 0.0, 0.94, false);
    AppendMaterialAsset(root, "grasstuft", "grasstuft",
        { 0.95, 0.95, 0.95, 1.0 }, 0.0, 0.88, true);
    AppendMaterialAsset(root, "tallgrass", "tallgrass",
        { 0.95, 0.95, 0.95, 1.0 }, 0.0, 0.88, true);
    AppendMaterialAsset(root, "creekrock", "creekrock",
        { 0.92, 0.92, 0.90, 1.0 }, 0.0, 0.86, false);
    // M7-05: estate detail props share the four-quadrant ManorDetailAtlas.
    AppendMaterialAsset(root, "manordoor", "manordoor",
        { 1.0, 1.0, 1.0, 1.0 }, 0.05, 0.86, false);
    AppendMaterialAsset(root, "manorfence", "manorfence",
        { 1.0, 1.0, 1.0, 1.0 }, 0.05, 0.86, false);
    AppendMaterialAsset(root, "lanternpost", "lanternpost",
        { 1.0, 1.0, 1.0, 1.0 }, 0.05, 0.86, false);
    AppendMaterialAsset(root, "stonewell", "stonewell",
        { 1.0, 1.0, 1.0, 1.0 }, 0.05, 0.86, false);
    AppendMaterialAsset(root, "woodenbench", "woodenbench",
        { 1.0, 1.0, 1.0, 1.0 }, 0.05, 0.86, false);
    AppendMaterialAsset(root, "firewoodstack", "firewoodstack",
        { 1.0, 1.0, 1.0, 1.0 }, 0.05, 0.86, false);
    AppendMaterialAsset(root, "stoneplanter", "stoneplanter",
        { 1.0, 1.0, 1.0, 1.0 }, 0.05, 0.86, false);
    // M7-05 completion: barrels reuse ManorDetailAtlas; pots/beds use GardenAtlas;
    // table food and tableware use FeastAtlas.
    AppendMaterialAsset(root, "woodenbarrel", "woodenbarrel",
        { 1.0, 1.0, 1.0, 1.0 }, 0.05, 0.86, false);
    AppendMaterialAsset(root, "flowerpot", "flowerpot",
        { 1.0, 1.0, 1.0, 1.0 }, 0.0, 0.82, true);
    AppendMaterialAsset(root, "gardenbed", "gardenbed",
        { 1.0, 1.0, 1.0, 1.0 }, 0.0, 0.82, true);
    AppendMaterialAsset(root, "tablewareset", "tablewareset",
        { 1.0, 1.0, 1.0, 1.0 }, 0.0, 0.52, false);

    Json roads = Json::Array();
    Json road = Json::Object();
    road["roadId"] = Json(1.0);
    road["name"] = Json("Demo001DirtApproach");
    road["closed"] = Json(false);
    Json points = Json::Array();
    for (const RoadPoint& p : kRoadPoints)
    {
        Json cp = Json::Object();
        cp["position"] = Vec3Json(Vector3(p.X, ManorHeight(p.X, p.Z) + 0.05f, p.Z));
        cp["width"] = Json(static_cast<double>(p.Width));
        cp["shoulderWidth"] = Json(static_cast<double>(p.ShoulderWidth));
        cp["bankAngle"] = Json(static_cast<double>(p.BankAngle));
        cp["surfaceType"] = Json(static_cast<double>(p.SurfaceType));
        points.PushBack(std::move(cp));
    }
    road["controlPoints"] = std::move(points);
    roads.PushBack(std::move(road));
    root["roads"] = std::move(roads);

    Json roadConfig = Json::Object();
    roadConfig["cellSize"] = Json(64.0);
    roadConfig["stationSpacing"] = Json(2.0);
    roadConfig["blendWidth"] = Json(2.0);
    roadConfig["conformOffset"] = Json(0.04);
    roadConfig["crownHeight"] = Json(0.08);
    roadConfig["maxGrade"] = Json(0.22);
    roadConfig["smoothingRadius"] = Json(5.0);
    roadConfig["textureTileMeters"] = Json(4.0);
    roadConfig["maxCullDistance"] = Json(256.0);
    roadConfig["applyEarthworksToSurface"] = Json(true);
    root["roadConfig"] = std::move(roadConfig);

    Json waters = Json::Array();
    Json water = Json::Object();
    water["id"] = Json(1.0);
    water["name"] = Json("ManorCreek");
    water["center"] = Vec3Json(Vector3(0.0f, kWaterLevel, kCreekBaseZ));
    water["radius"] = Json(72.0);
    water["waterLevel"] = Json(static_cast<double>(kWaterLevel));
    water["enabled"] = Json(true);
    waters.PushBack(std::move(water));
    root["waters"] = std::move(waters);

    Json env = Json::Object();
    env["worldSize"] = Json(static_cast<double>(kWorldSpan));
    env["sunHour"] = Json(10.0);
    env["sunDirection"] = Vec3Json(Vector3(0.5000f, 0.6634f, -0.5567f));
    env["sunColor"] = Vec3Json(Vector3(2.0f, 1.75f, 1.40f));
    env["ambientColor"] = Vec3Json(Vector3(0.42f, 0.52f, 0.66f));
    env["fogColor"] = Vec3Json(Vector3(0.72f, 0.78f, 0.82f));
    env["fogDensity"] = Json(0.0035);
    env["skyIntensity"] = Json(1.0);
    env["exposure"] = Json(1.0);
    env["waterLevel"] = Json(static_cast<double>(kWaterLevel));
    env["splatLayers"] = Json::Array();
    env["splatLayers"].PushBack(Json("MeadowGrass_BaseColor"));
    env["splatLayers"].PushBack(Json("DirtRoad_BaseColor"));
    env["splatLayers"].PushBack(Json("CreekBank_BaseColor"));
    env["splatLayers"].PushBack(Json("ForestFloor_BaseColor"));
    root["environment"] = std::move(env);

    // Per-control-point metadata mirrored on the corresponding entities.
    if (const Json* sceneEntities = root.Find("entities"); sceneEntities && sceneEntities->IsArray())
    {
        Json updated = Json::Array();
        for (const Json& item : sceneEntities->GetArray())
        {
            Json copy = item;
            const std::string name = item.Find("name") ? item.Find("name")->AsString() : "";
            const std::string prefix = "RoadControlPoint_";
            if (name.rfind(prefix, 0) == 0)
            {
                const int32_t index = std::atoi(name.c_str() + prefix.size());
                if (index >= 0 && static_cast<std::size_t>(index) < kRoadPoints.size())
                {
                    const RoadPoint& p = kRoadPoints[static_cast<std::size_t>(index)];
                    Json meta = Json::Object();
                    meta["roadId"] = Json(1.0);
                    meta["index"] = Json(static_cast<double>(index));
                    meta["width"] = Json(static_cast<double>(p.Width));
                    meta["shoulderWidth"] = Json(static_cast<double>(p.ShoulderWidth));
                    meta["bankAngle"] = Json(static_cast<double>(p.BankAngle));
                    meta["surfaceType"] = Json(static_cast<double>(p.SurfaceType));
                    copy["roadControlPoint"] = std::move(meta);
                }
            }
            updated.PushBack(std::move(copy));
        }
        root["entities"] = std::move(updated);
    }

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out)
    {
        error = "Failed to write augmented scene: " + path.string();
        return;
    }
    const std::string text = root.Dump(2);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!out) error = "Failed to flush augmented scene: " + path.string();
}

bool VerifyScene(const std::filesystem::path& path, std::string& error)
{
    World world;
    if (!Serialization::SceneSerializer::LoadFromFile(world, nullptr, path, error))
    {
        return false;
    }
    std::ifstream in(path, std::ios::binary);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    Json root;
    if (!Json::Parse(buffer.str(), root, error)) return false;

    uint32_t terrainChunks = 0;
    uint32_t trees = 0;
    uint32_t shrubs = 0;
    uint32_t flowers = 0;
    uint32_t dining = 0;
    uint32_t roadEntities = 0;
    uint32_t characters = 0;
    uint32_t animations = 0;
    uint32_t lights = 0;
    uint32_t cameras = 0;
    uint32_t listeners = 0;
    uint32_t staticPhysics = 0;
    uint32_t meshes = 0;
    for (const Entity& entity : world.GetEntities())
    {
        const std::string& name = entity.GetName();
        const EntityId id = entity.GetId();
        terrainChunks += world.GetComponent<TerrainComponent>(id) ? 1u : 0u;
        meshes += world.GetComponent<MeshRendererComponent>(id) ? 1u : 0u;
        characters += world.GetComponent<CharacterComponent>(id) ? 1u : 0u;
        animations += world.GetComponent<AnimationComponent>(id) ? 1u : 0u;
        lights += world.GetComponent<LightComponent>(id) ? 1u : 0u;
        cameras += world.GetComponent<CameraComponent>(id) ? 1u : 0u;
        listeners += world.GetComponent<AudioListenerComponent>(id) ? 1u : 0u;
        if (const PhysicsComponent* physics = world.GetComponent<PhysicsComponent>(id))
        {
            if (physics->Motion == PhysicsComponent::MotionType::Static &&
                physics->Enabled) ++staticPhysics;
        }
        if (name.rfind("Tree_", 0) == 0) ++trees;
        if (name.rfind("Shrub_", 0) == 0) ++shrubs;
        if (name.rfind("Flower_", 0) == 0) ++flowers;
        if (name.find("Collider") == std::string::npos &&
            (name.rfind("DiningTable", 0) == 0 || name.rfind("DiningChair", 0) == 0 ||
             name == "OutdoorDiningSet")) ++dining;
        if (name.rfind("RoadControlPoint_", 0) == 0) ++roadEntities;
    }

    uint32_t roadControlPoints = 0;
    uint32_t dirtControlPoints = 0;
    if (const Json* roads = root.Find("roads"); roads && roads->IsArray())
    {
        for (const Json& road : roads->GetArray())
        {
            if (const Json* pts = road.Find("controlPoints"); pts && pts->IsArray())
            {
                for (const Json& cp : pts->GetArray())
                {
                    ++roadControlPoints;
                    if (cp.Find("surfaceType") &&
                        std::abs(cp.Find("surfaceType")->AsFloat() - 2.0f) < 0.01f)
                    {
                        ++dirtControlPoints;
                    }
                }
            }
        }
    }
    uint32_t waterAnchors = 0;
    if (const Json* waters = root.Find("waters"); waters && waters->IsArray())
    {
        waterAnchors = static_cast<uint32_t>(waters->Size());
    }

    // Full SceneSerializer round-trip check on component counts.
    std::string serialized;
    if (!Serialization::SceneSerializer::SaveToString(
            world, nullptr, "Demo001Manor", serialized, error))
    {
        return false;
    }
    World reloaded;
    if (!Serialization::SceneSerializer::LoadFromString(reloaded, nullptr, serialized, error))
    {
        return false;
    }

    bool hasSurfaceEntities = false;
    if (world.FindEntityByName("TerrainSurface") &&
        world.FindEntityByName("DirtRoadSurface") &&
        world.FindEntityByName("CreekWaterSurface") &&
        world.FindEntityByName("OutdoorDiningSet"))
    {
        hasSurfaceEntities = true;
    }

    const bool ok = terrainChunks == 1u && trees >= 12u && shrubs >= 10u &&
        flowers >= 20u && dining == 6u && roadEntities == 8u &&
        roadControlPoints == 8u && dirtControlPoints == 8u &&
        waterAnchors == 1u && characters == 1u && animations == 1u &&
        lights == 2u && cameras == 1u && listeners == 1u &&
        // 97 visible MeshRenderers (M8-03 adds the interactive ManorFrontDoor)
        // plus 1 hidden CreekWaterSurface anchor; still well below
        // kMaxRenderItems = 128.
        staticPhysics >= 7u && meshes >= 68u && meshes <= 98u &&
        hasSurfaceEntities &&
        reloaded.GetEntityCount() == world.GetEntityCount();
    std::cout << "VERIFIED '" << path.string() << "'"
              << " entities=" << world.GetEntityCount()
              << " terrainChunks=" << terrainChunks
              << " trees=" << trees
              << " shrubs=" << shrubs
              << " flowers=" << flowers
              << " dining=" << dining
              << " roadControlPoints=" << roadControlPoints
              << " dirtControlPoints=" << dirtControlPoints
              << " waterAnchors=" << waterAnchors
              << " characters=" << characters
              << " animations=" << animations
              << " staticPhysics=" << staticPhysics
              << " meshes=" << meshes
              << " roundTripEntities=" << reloaded.GetEntityCount()
              << '\n';
    if (!ok) error = "Scene verification assertions failed";
    return ok;
}

} // namespace

int main(int argc, char** argv)
{
    std::filesystem::path outputPath = "Content/Demo001/Scenes/Demo001Manor.scene.json";
    bool verifyOnly = false;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg.rfind("--out=", 0) == 0)
        {
            outputPath = arg.substr(6);
        }
        else if (arg == "--verify")
        {
            verifyOnly = true;
        }
        else if (arg == "--help" || arg == "-h")
        {
            std::cout << "AetherDemo001SceneBuilder - Demo001 M2 scene generator\n"
                      << "  --out=<path>   Output scene JSON "
                         "(default Content/Demo001/Scenes/Demo001Manor.scene.json)\n"
                      << "  --verify       Load, round-trip and validate an existing scene JSON\n"
                      << "  --help         Show this help\n";
            return 0;
        }
    }

    if (verifyOnly)
    {
        std::string error;
        if (!VerifyScene(outputPath, error))
        {
            std::cerr << "Verification failed: " << error << '\n';
            return 1;
        }
        return 0;
    }

    World world;
    if (!BuildDemo001Scene(world))
    {
        std::cerr << "Failed to build Demo001 manor scene\n";
        return 2;
    }
    std::filesystem::create_directories(outputPath.parent_path());
    std::string error;
    if (!Serialization::SceneSerializer::SaveToFile(
            world, nullptr, "Demo001Manor", outputPath, error))
    {
        std::cerr << "Failed to save scene: " << error << '\n';
        return 3;
    }
    AugmentSceneJson(outputPath, error);
    if (!error.empty())
    {
        std::cerr << "Failed to augment scene: " << error << '\n';
        return 4;
    }
    if (!VerifyScene(outputPath, error))
    {
        std::cerr << "Generated scene failed verification: " << error << '\n';
        return 5;
    }
    std::cout << "GENERATED '" << outputPath.string()
              << "' (" << std::filesystem::file_size(outputPath) << " bytes)\n";
    return 0;
}
