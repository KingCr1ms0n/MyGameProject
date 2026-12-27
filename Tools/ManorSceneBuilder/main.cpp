// Populates a Scene::World from Content/Models/ManorEstate.gltf and writes the
// data-driven scene file Content/Scenes/ManorEstate.scene.json.
//
// Run from the project root: AetherManorSceneBuilder <project-root>

#include <filesystem>
#include <iostream>
#include <string>

#include "Renderer/Scene/SceneRenderer.h"
#include "Resource/Import/DefaultImporters.h"
#include "Scene/Component/CameraComponent.h"
#include "Scene/Component/LightComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"

namespace
{

using namespace Aether;

Scene::Entity AddEntity(
    Scene::World& world, const char* name,
    const Math::Vector3& position, const Math::Vector3& rotation)
{
    Scene::Entity entity = world.CreateEntity(name);
    Scene::TransformComponent transform;
    transform.Position = position;
    transform.Rotation = rotation;
    transform.RefreshLocal();
    world.AddComponent<Scene::TransformComponent>(entity.GetId(), transform);
    return entity;
}

} // namespace

int main(int argc, char** argv)
{
    const std::filesystem::path root = argc > 1
        ? std::filesystem::path(argv[1]) : std::filesystem::current_path();
    Resource::AssetManager assets;
    assets.SetRootDirectory(root / "Content");
    Resource::RegisterDefaultImporters(assets);

    Scene::World world;
    std::string error;
    if (!Renderer::SceneRenderer::PopulateGltfScene(
            "models/manorestate.gltf", world, assets, error))
    {
        std::cerr << "Failed to populate glTF scene: " << error << "\n";
        return 1;
    }

    Scene::Entity camera = AddEntity(
        world, "MainCamera", { 0.0f, 3.6f, -18.0f }, { -0.021f, 0.0f, 0.0f });
    world.AddComponent<Scene::CameraComponent>(camera.GetId());

    // Warm afternoon sun matching the procedural manor's light direction.
    Scene::Entity sun = AddEntity(
        world, "SunLight", { 0.0f, 0.0f, 0.0f }, { 0.6683f, -0.6109f, 0.0f });
    Scene::LightComponent sunLight;
    sunLight.LightType = Scene::LightComponent::Type::Directional;
    sunLight.Color = { 0.90f, 0.79f, 0.63f };
    sunLight.Intensity = 4.94f;
    sunLight.CastShadow = false;
    world.AddComponent<Scene::LightComponent>(sun.GetId(), sunLight);

    for (int side = -1; side <= 1; side += 2)
    {
        Scene::Entity lantern = AddEntity(
            world, side < 0 ? "LanternLightLeft" : "LanternLightRight",
            { 3.6f * side, 1.95f, -4.75f }, { 0.0f, 0.0f, 0.0f });
        Scene::LightComponent light;
        light.LightType = Scene::LightComponent::Type::Point;
        light.Color = { 1.0f, 0.62f, 0.28f };
        light.Intensity = 10.0f;
        light.Range = 11.0f;
        light.CastShadow = true;
        world.AddComponent<Scene::LightComponent>(lantern.GetId(), light);
    }

    Scene::Entity accent = AddEntity(
        world, "FacadeAccentSpot", { -8.5f, 7.5f, -9.5f }, { 0.3819f, 0.8636f, 0.0f });
    Scene::LightComponent spot;
    spot.LightType = Scene::LightComponent::Type::Spot;
    spot.Color = { 0.95f, 0.90f, 0.78f };
    spot.Intensity = 18.0f;
    spot.Range = 34.0f;
    spot.InnerConeAngle = Math::DegreesToRadians(24.0f);
    spot.OuterConeAngle = Math::DegreesToRadians(44.0f);
    spot.CastShadow = false;
    world.AddComponent<Scene::LightComponent>(accent.GetId(), spot);

    const std::filesystem::path scenePath = root / "Content/Scenes/ManorEstate.scene.json";
    std::filesystem::create_directories(scenePath.parent_path());
    if (!Scene::Serialization::SceneSerializer::SaveToFile(
            world, &assets, "ManorEstate", scenePath, error))
    {
        std::cerr << "Failed to save scene: " << error << "\n";
        return 1;
    }
    std::cout << "wrote " << scenePath << " (" << std::filesystem::file_size(scenePath)
              << " bytes), " << world.GetEntityCount() << " entities, "
              << assets.GetRecordCount() << " asset records\n";
    return 0;
}
