// OW-024 deterministic generator for the Open World integration test scene.
//
// Produces Content/Scenes/OpenWorldTest.scene.json through the real
// SceneSerializer so the file is a second fully loadable integration test base
// alongside Content/Scenes/ManorEstate.scene.json.
//
// Usage:
//   AetherOpenWorldSceneBuilder [--out=<path>] [--verify]

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "Scene/Component/CameraComponent.h"
#include "Scene/Component/CharacterComponent.h"
#include "Scene/Component/LightComponent.h"
#include "Scene/Component/MeshRendererComponent.h"
#include "Scene/Component/NpcComponent.h"
#include "Scene/Component/TerrainComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"

namespace
{

using namespace Aether;
using namespace Aether::Scene;
using namespace Aether::Math;

constexpr uint32_t kGlobalResolution = 129u;
constexpr float kGlobalWorldSize = 128.0f;
constexpr uint32_t kChunkResolution = 33u;
constexpr float kChunkWorldSize = 64.0f;

Entity AddEntityWithTransform(
    World& world,
    std::string name,
    const Vector3& position,
    EntityId parent = EntityId{})
{
    Entity entity = world.CreateEntity(std::move(name));
    auto& transform = world.AddComponent<TransformComponent>(entity.GetId());
    transform.Position = position;
    transform.Rotation = Vector3::Zero();
    transform.Scale = Vector3::One();
    transform.Parent = parent;
    return entity;
}

// Builds one World Partition terrain chunk whose quantized heights and splat
// weights are sampled from the shared global heightfield, so adjacent chunks
// join seamlessly while remaining independently serialized.
TerrainComponent BuildChunkTerrain(
    const TerrainComponent& global, float offsetX, float offsetZ)
{
    TerrainComponent chunk;
    chunk.Resolution = kChunkResolution;
    chunk.WorldSize = kChunkWorldSize;
    chunk.MinHeight = global.MinHeight;
    chunk.MaxHeight = global.MaxHeight;
    chunk.Origin = Vector3(offsetX, 0.0f, offsetZ);
    const std::size_t count =
        static_cast<std::size_t>(kChunkResolution) * kChunkResolution;
    chunk.QuantizedHeights.resize(count);
    chunk.SplatWeights.resize(count * TerrainComponent::kLayerCount);
    const float step = chunk.Spacing();
    for (uint32_t z = 0; z < kChunkResolution; ++z)
    {
        for (uint32_t x = 0; x < kChunkResolution; ++x)
        {
            const float wx = offsetX + static_cast<float>(x) * step;
            const float wz = offsetZ + static_cast<float>(z) * step;
            const float height = global.HeightAt(wx, wz);
            const float normalized =
                std::clamp((height - chunk.MinHeight) /
                    (chunk.MaxHeight - chunk.MinHeight), 0.0f, 1.0f);
            const std::size_t index = static_cast<std::size_t>(z) * kChunkResolution + x;
            chunk.QuantizedHeights[index] =
                static_cast<uint16_t>(std::lround(normalized * 65535.0f));
            float weights[TerrainComponent::kLayerCount]{};
            global.LayerAt(wx, wz, weights, TerrainComponent::kLayerCount);
            uint32_t sum = 0;
            for (uint32_t layer = 0; layer < TerrainComponent::kLayerCount; ++layer)
            {
                const auto byte = static_cast<uint8_t>(std::lround(weights[layer] * 255.0f));
                chunk.SplatWeights[index * TerrainComponent::kLayerCount + layer] = byte;
                sum += byte;
            }
            if (sum > 0u)
            {
                auto begin = chunk.SplatWeights.begin() +
                    static_cast<std::ptrdiff_t>(index * TerrainComponent::kLayerCount);
                auto end = begin + TerrainComponent::kLayerCount;
                const auto maxIt = std::max_element(begin, end);
                *maxIt = static_cast<uint8_t>(static_cast<uint32_t>(*maxIt) + 255u - sum);
            }
        }
    }
    return chunk;
}

bool BuildOpenWorldScene(World& world)
{
    TerrainComponent global;
    global.GenerateProcedural(kGlobalResolution, kGlobalWorldSize, 8.0f);
    // Shift the global reference heightfield to [-64, 64] x [-64, 64] so the
    // 2x2 chunk seam coincides with x=0 / z=0 (the partition boundary markers)
    // and all vegetation, road, water and gameplay anchors stay inside terrain.
    global.Origin = Vector3(-0.5f * kGlobalWorldSize, 0.0f, -0.5f * kGlobalWorldSize);
    if (!global.IsValid())
    {
        return false;
    }

    Entity root = AddEntityWithTransform(world, "OpenWorldRoot", Vector3::Zero());

    // 4 independently serialized World Partition terrain chunks (2x2).
    for (uint32_t qz = 0; qz < 2; ++qz)
    {
        for (uint32_t qx = 0; qx < 2; ++qx)
        {
            const float offsetX = (static_cast<float>(qx) - 1.0f) * kChunkWorldSize;
            const float offsetZ = (static_cast<float>(qz) - 1.0f) * kChunkWorldSize;
            Entity chunk = AddEntityWithTransform(
                world,
                "TerrainChunk_" + std::to_string(qx) + "_" + std::to_string(qz),
                Vector3(offsetX, 0.0f, offsetZ),
                root.GetId());
            world.AddComponent<TerrainComponent>(chunk.GetId()) =
                BuildChunkTerrain(global, offsetX, offsetZ);
        }
    }

    // Vegetation anchors / biome clusters distributed deterministically.
    for (uint32_t i = 0; i < 24; ++i)
    {
        const float phase = static_cast<float>(i) * 2.3999632f;
        const float radius = 7.0f + static_cast<float>(i % 6) * 5.5f;
        const float x = std::cos(phase) * radius;
        const float z = std::sin(phase) * radius;
        if (std::abs(x) < 5.0f && std::abs(z) < 5.0f)
        {
            continue;
        }
        Entity tree = AddEntityWithTransform(
            world, "VegetationCluster_" + std::to_string(i),
            Vector3(x, global.HeightAt(x, z), z), root.GetId());
        auto& mesh = world.AddComponent<MeshRendererComponent>(tree.GetId());
        mesh.Visible = true;
        mesh.CastShadow = true;
        mesh.ReceiveShadow = true;
    }

    // Lake surface and shoreline marker.
    Entity water = AddEntityWithTransform(
        world, "WaterLake", Vector3(-12.0f, -0.35f, 14.0f), root.GetId());
    world.AddComponent<MeshRendererComponent>(water.GetId()).Visible = true;

    // Spline road control points crossing two terrain chunks.
    for (uint32_t i = 0; i < 8; ++i)
    {
        const float t = static_cast<float>(i) / 7.0f;
        const float x = -36.0f + t * 72.0f;
        const float z = -4.0f + 14.0f * std::sin(t * 3.14159265f);
        Entity road = AddEntityWithTransform(
            world, "RoadControl_" + std::to_string(i),
            Vector3(x, global.HeightAt(x, z) + 0.05f, z), root.GetId());
        world.AddComponent<MeshRendererComponent>(road.GetId()).Visible = true;
    }

    // World Partition cell boundary markers at x=0 and z=0.
    for (uint32_t i = 0; i < 7; ++i)
    {
        const float offset = -30.0f + static_cast<float>(i) * 10.0f;
        Entity bx = AddEntityWithTransform(
            world, "PartitionBoundary_X_" + std::to_string(i),
            Vector3(0.0f, global.HeightAt(0.0f, offset), offset), root.GetId());
        world.AddComponent<MeshRendererComponent>(bx.GetId()).Visible = true;
        Entity bz = AddEntityWithTransform(
            world, "PartitionBoundary_Z_" + std::to_string(i),
            Vector3(offset, global.HeightAt(offset, 0.0f), 0.0f), root.GetId());
        world.AddComponent<MeshRendererComponent>(bz.GetId()).Visible = true;
    }

    // Player character and NPC entities with full serialized components.
    const float playerX = -8.0f;
    const float playerZ = 6.0f;
    Entity player = AddEntityWithTransform(
        world, "PlayerCharacter",
        Vector3(playerX, global.HeightAt(playerX, playerZ), playerZ), root.GetId());
    world.AddComponent<CharacterComponent>(player.GetId());

    const float npcPositions[3][2] = {
        { -3.0f, 8.0f }, { 4.0f, 5.0f }, { 9.0f, -2.0f }
    };
    for (uint32_t i = 0; i < 3; ++i)
    {
        const float x = npcPositions[i][0];
        const float z = npcPositions[i][1];
        Entity npc = AddEntityWithTransform(
            world, "Npc_" + std::to_string(i),
            Vector3(x, global.HeightAt(x, z), z), root.GetId());
        auto& component = world.AddComponent<NpcComponent>(npc.GetId());
        component.BehaviorTree = "Content/Scripts/NpcBehavior.lua";
        component.GroupId = 1u;
        component.HomePosition = Vector3(x, global.HeightAt(x, z), z);
        component.GoalPosition = Vector3(x + 4.0f, global.HeightAt(x + 4.0f, z), z);
        component.Active = true;
    }

    // Morning 10:00 directional sun consistent with the golden scenes.
    Entity sun = AddEntityWithTransform(
        world, "SunLight", Vector3::Zero(), root.GetId());
    auto& light = world.AddComponent<LightComponent>(sun.GetId());
    light.LightType = LightComponent::Type::Directional;
    light.Color = Vector3(1.0f, 0.92f, 0.80f);
    light.Intensity = 2.6f;
    light.CastShadow = true;

    Entity camera = AddEntityWithTransform(
        world, "OpenWorldCamera", Vector3(-24.0f, 16.0f, 30.0f), root.GetId());
    auto& cameraComponent = world.AddComponent<CameraComponent>(camera.GetId());
    cameraComponent.Active = true;
    cameraComponent.FieldOfViewY = 60.0f * 3.14159265f / 180.0f;

    return world.GetEntityCount() >= 45u;
}

} // namespace

int main(int argc, char** argv)
{
    std::filesystem::path outputPath = "Content/Scenes/OpenWorldTest.scene.json";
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
            std::cout << "AetherOpenWorldSceneBuilder - OW-024 scene generator\n"
                      << "  --out=<path>   Output scene JSON (default Content/Scenes/OpenWorldTest.scene.json)\n"
                      << "  --verify       Load and validate an existing scene JSON\n"
                      << "  --help         Show this help\n";
            return 0;
        }
    }

    if (verifyOnly)
    {
        World world;
        std::string error;
        if (!Serialization::SceneSerializer::LoadFromFile(world, nullptr, outputPath, error))
        {
            std::cerr << "Failed to load scene: " << error << '\n';
            return 1;
        }
        uint32_t terrainChunks = 0;
        uint32_t characters = 0;
        uint32_t npcs = 0;
        for (const Entity& entity : world.GetEntities())
        {
            terrainChunks += world.GetComponent<TerrainComponent>(entity.GetId()) ? 1u : 0u;
            characters += world.GetComponent<CharacterComponent>(entity.GetId()) ? 1u : 0u;
            npcs += world.GetComponent<NpcComponent>(entity.GetId()) ? 1u : 0u;
        }
        std::cout << "VERIFIED scene '" << outputPath.string()
                  << "' entities=" << world.GetEntityCount()
                  << " terrainChunks=" << terrainChunks
                  << " characters=" << characters
                  << " npcs=" << npcs << '\n';
        return (terrainChunks == 4u && characters == 1u && npcs == 3u) ? 0 : 2;
    }

    World world;
    if (!BuildOpenWorldScene(world))
    {
        std::cerr << "Failed to build open world scene\n";
        return 3;
    }
    std::filesystem::create_directories(outputPath.parent_path());
    std::string error;
    if (!Serialization::SceneSerializer::SaveToFile(
            world, nullptr, "OpenWorldTest", outputPath, error))
    {
        std::cerr << "Failed to save scene: " << error << '\n';
        return 4;
    }

    World reloaded;
    if (!Serialization::SceneSerializer::LoadFromFile(reloaded, nullptr, outputPath, error))
    {
        std::cerr << "Scene round-trip failed: " << error << '\n';
        return 5;
    }
    std::cout << "GENERATED '" << outputPath.string()
              << "' entities=" << reloaded.GetEntityCount() << '\n';
    return 0;
}
