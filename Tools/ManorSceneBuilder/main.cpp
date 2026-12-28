// Populates a Scene::World from Content/Models/ManorEstate.gltf and writes the
// data-driven scene file Content/Scenes/ManorEstate.scene.json.
//
// Run from the project root: AetherManorSceneBuilder <project-root>

#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>

#include "Renderer/Scene/SceneRenderer.h"
#include "Resource/Import/DefaultImporters.h"
#include "Scene/Component/AnimationComponent.h"
#include "Scene/Component/AudioListenerComponent.h"
#include "Scene/Component/AudioSourceComponent.h"
#include "Scene/Component/CameraComponent.h"
#include "Scene/Component/LightComponent.h"
#include "Scene/Component/MeshRendererComponent.h"
#include "Scene/Component/PhysicsComponent.h"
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

    // Stage 8: append the rigged/skinned wind-animated banner glTF to the
    // same data-driven world so animation, rendering and serialization share
    // one asset namespace.
    if (!Renderer::SceneRenderer::PopulateGltfScene(
            "models/animatedbanner.gltf", world, assets, error))
    {
        std::cerr << "Failed to populate animated banner scene: " << error << "\n";
        return 1;
    }
    Scene::Entity bannerAnchor = AddEntity(
        world, "BannerAnchor", { 6.5f, 0.0f, -8.5f }, { 0.0f, 0.25f, 0.0f });
    for (const auto& entity : world.GetEntities())
    {
        const std::string& name = entity.GetName();
        if (name.rfind("Banner", 0) != 0 || entity.GetId() == bannerAnchor.GetId())
        {
            continue;
        }
        const auto* transform = world.GetComponent<Scene::TransformComponent>(entity.GetId());
        if (!transform || !transform->Parent.IsValid())
        {
            world.SetParent(entity.GetId(), bannerAnchor.GetId());
        }
    }
    world.ForEachComponent<Scene::MeshRendererComponent>(
        [&](Scene::EntityId id, const Scene::MeshRendererComponent& mesh)
    {
        const auto* record = assets.Find(mesh.MeshAsset);
        if (record && record->SourcePath.rfind("models/animatedbanner.gltf", 0) == 0)
        {
            Scene::AnimationComponent animation;
            animation.SkeletonPath = "models/animatedbanner.gltf#skeleton.0";
            animation.ClipPaths = {
                "models/animatedbanner.gltf#clip.0",
                "models/animatedbanner.gltf#clip.1"
            };
            animation.InitialClip = 1; // Breeze by default
            animation.Speed = 1.0f;
            animation.Loop = true;
            animation.AutoPlay = true;
            world.AddComponent<Scene::AnimationComponent>(id, std::move(animation));
        }
    });

    Scene::Entity camera = AddEntity(
        world, "MainCamera", { 0.0f, 3.6f, -18.0f }, { -0.021f, 0.0f, 0.0f });
    world.AddComponent<Scene::CameraComponent>(camera.GetId());
    world.AddComponent<Scene::AudioListenerComponent>(camera.GetId());

    // 10:00 AM sun (40 deg N, equinox): altitude 41.56 deg, azimuth 138.07 deg
    // (south-east). With +X=east, -Z=south, +Y=up the direction toward the sun
    // is (0.5000, 0.6634, -0.5567), so the light travel direction is
    // (-0.5000, -0.6634, 0.5567) and the Euler rotation is (0.725372, -0.731818, 0).
    Scene::Entity sun = AddEntity(
        world, "SunLight", { 0.0f, 0.0f, 0.0f }, { 0.725372f, -0.731818f, 0.0f });
    Scene::LightComponent sunLight;
    sunLight.LightType = Scene::LightComponent::Type::Directional;
    sunLight.Color = { 1.00f, 0.92f, 0.80f };
    sunLight.Intensity = 7.80f;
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

    // --- Stage 8 physics: static ground / manor shell, sensor and rigid bodies ---
    auto addStaticCollider = [&](const char* name, const Math::Vector3& position,
                                 const Math::Vector3& halfExtents, bool sensor = false)
    {
        Scene::Entity entity = AddEntity(world, name, position, { 0.0f, 0.0f, 0.0f });
        Scene::PhysicsComponent physics;
        physics.Shape = Scene::PhysicsComponent::ShapeType::Box;
        physics.Motion = Scene::PhysicsComponent::MotionType::Static;
        physics.HalfExtents = halfExtents;
        physics.IsSensor = sensor;
        physics.Layer = sensor ? 2u : 0u;
        world.AddComponent<Scene::PhysicsComponent>(entity.GetId(), physics);
        return entity;
    };
    addStaticCollider("ManorGroundCollider", { 0.0f, -0.1f, 0.0f }, { 45.0f, 0.1f, 45.0f });
    addStaticCollider("ManorMainHallCollider", { 0.0f, 5.0f, -0.5f }, { 11.5f, 5.0f, 6.0f });
    addStaticCollider("EntranceTrigger", { 0.0f, 1.5f, -7.0f }, { 2.0f, 1.5f, 0.5f }, true);

    const auto sphereId = Resource::AssetId::FromPath(
        Resource::AssetType::Mesh, "builtin://sphere");
    assets.RegisterSource(Resource::AssetType::Mesh, "builtin://sphere");
    for (int i = -1; i <= 1; ++i)
    {
        Scene::Entity barrel = AddEntity(
            world, ("CourtyardBarrel_" + std::to_string(i + 1)).c_str(),
            { 1.4f * i, 1.2f + 0.4f * std::abs(i), -10.2f }, { 0.0f, 0.0f, 0.0f });
        Scene::MeshRendererComponent mesh;
        mesh.MeshAsset = sphereId;
        world.AddComponent<Scene::MeshRendererComponent>(barrel.GetId(), mesh);

        Scene::PhysicsComponent physics;
        physics.Shape = Scene::PhysicsComponent::ShapeType::Sphere;
        physics.Motion = Scene::PhysicsComponent::MotionType::Dynamic;
        physics.Radius = 0.45f;
        physics.Mass = 5.0f;
        physics.Friction = 0.6f;
        physics.Restitution = 0.25f;
        physics.Layer = 1u;
        world.AddComponent<Scene::PhysicsComponent>(barrel.GetId(), physics);
    }

    // --- Stage 8 spatial audio emitters ---
    auto addAudio = [&](const char* name, const Math::Vector3& position,
                        const char* file, float volume, float minDist, float maxDist)
    {
        Scene::Entity entity = AddEntity(world, name, position, { 0.0f, 0.0f, 0.0f });
        Scene::AudioSourceComponent audio;
        audio.AudioPath = file;
        audio.Volume = volume;
        audio.MinDistance = minDist;
        audio.MaxDistance = maxDist;
        audio.Rolloff = 1.2f;
        audio.Loop = true;
        audio.AutoPlay = true;
        audio.Spatialization = true;
        world.AddComponent<Scene::AudioSourceComponent>(entity.GetId(), audio);
    };
    addAudio("AmbientWind", { 0.0f, 3.0f, -12.0f }, "audio/manorwind.wav", 0.22f, 6.0f, 45.0f);
    addAudio("FountainWater", { 0.0f, 0.5f, -10.0f }, "audio/manorfountain.wav", 0.55f, 1.5f, 18.0f);
    addAudio("GardenBirds", { -8.0f, 4.0f, -9.0f }, "audio/manorbirds.wav", 0.35f, 2.0f, 22.0f);
    addAudio("ManorBell", { 0.0f, 9.0f, -3.0f }, "audio/manorbell.wav", 0.30f, 3.0f, 30.0f);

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
