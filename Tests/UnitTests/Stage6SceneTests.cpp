#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "Resource/Asset/AssetId.h"
#include "Resource/Asset/AssetManager.h"
#include "Resource/Import/GLTFImporter.h"
#include "Resource/Import/TextureImporter.h"
#include "Resource/Material/MaterialResource.h"
#include "Scene/Component/CameraComponent.h"
#include "Scene/Component/LightComponent.h"
#include "Scene/Component/MeshRendererComponent.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"

using namespace Aether;
using namespace Aether::Resource;
using namespace Aether::Scene;
using namespace Aether::Scene::Serialization;

namespace
{

constexpr const char* kMinimalGlTF = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"name":"Root","children":[1],"mesh":0},{"name":"Child","translation":[1,2,3]}],"meshes":[{"name":"Tri","primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"indices":3,"material":0}]}],"materials":[{"name":"Red","pbrMetallicRoughness":{"baseColorFactor":[1,0,0,1],"metallicFactor":0.25,"roughnessFactor":0.75}}],"buffers":[{"byteLength":108,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAAAAAAAAgD8AAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAACAPwAAAAAAAIA/AAABAAIAAAABAAIA"}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":96,"byteStride":32,"target":34962},{"buffer":0,"byteOffset":96,"byteLength":12,"target":34963}],"accessors":[{"bufferView":0,"byteOffset":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},{"bufferView":0,"byteOffset":12,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":0,"byteOffset":24,"componentType":5126,"count":3,"type":"VEC2"},{"bufferView":1,"byteOffset":0,"componentType":5123,"count":6,"type":"SCALAR"}]})";

// 2x2 RGBA PNG: (255,0,0), (0,255,0) / (0,0,255), (255,255,255)
constexpr const char* kTestPngBase64 =
    "iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAYAAABytg0kAAAAEklEQVR4nGP4z8DwHwyBNBgAAEnICff5q7YNAAAAAElFTkSuQmCC";

std::vector<uint8_t> DecodeBase64(std::string_view text)
{
    static constexpr std::string_view kAlphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::vector<uint8_t> out;
    uint32_t accumulator = 0;
    int bits = 0;
    for (char c : text)
    {
        if (c == '=') break;
        const std::size_t index = kAlphabet.find(c);
        if (index == std::string_view::npos) continue;
        accumulator = (accumulator << 6) | static_cast<uint32_t>(index);
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((accumulator >> bits) & 0xFF));
        }
    }
    return out;
}

void PopulateDemoWorld(World& world, AssetManager& assets)
{
    assets.RegisterSource(AssetType::Mesh, "models/table.gltf");
    const AssetId materialId = AssetId::FromPath(AssetType::Material, "materials/wood.json");
    auto material = std::make_shared<MaterialResource>();
    material->Name = "Wood";
    material->BaseColor = { 0.6f, 0.3f, 0.1f, 1.0f };
    material->Metallic = 0.1f;
    material->Roughness = 0.8f;
    assets.Register(materialId, "materials/wood.json", AssetOrigin::Runtime,
        std::static_pointer_cast<void>(material), std::type_index(typeid(MaterialResource)));

    Entity root = world.CreateEntity("Root");
    auto& rootTransform = world.AddComponent<TransformComponent>(root.GetId());
    rootTransform.Position = { 1.0f, 2.0f, 3.0f };
    rootTransform.Rotation = { 0.0f, 0.5f, 0.0f };
    rootTransform.Scale = { 2.0f, 2.0f, 2.0f };

    Entity child = world.CreateEntity("Child");
    auto& childTransform = world.AddComponent<TransformComponent>(child.GetId());
    childTransform.Position = { 0.0f, 1.0f, 0.0f };
    world.SetParent(child.GetId(), root.GetId());

    auto& mesh = world.AddComponent<MeshRendererComponent>(child.GetId());
    mesh.MeshAsset = AssetId::FromPath(AssetType::Mesh, "models/table.gltf");
    mesh.MaterialAsset = materialId;
    mesh.Visible = true;
    mesh.CastShadow = false;
    mesh.ReceiveShadow = true;
    mesh.SubmeshIndex = 2;

    auto& camera = world.AddComponent<CameraComponent>(root.GetId());
    camera.FieldOfViewY = 0.9f;
    camera.NearPlane = 0.2f;
    camera.FarPlane = 500.0f;
    camera.Active = true;

    Entity sun = world.CreateEntity("Sun");
    auto& sunTransform = world.AddComponent<TransformComponent>(sun.GetId());
    sunTransform.Rotation = { -0.4f, 0.7f, 0.0f };
    auto& light = world.AddComponent<LightComponent>(sun.GetId());
    light.LightType = LightComponent::Type::Directional;
    light.Intensity = 3.5f;
    light.Color = { 1.0f, 0.9f, 0.8f };
    world.UpdateTransforms();
}

} // namespace

TEST(AssetIdTests, CanonicalPathProducesStableTypeScopedIdentity)
{
    const AssetId a = AssetId::FromPath(AssetType::Mesh, "Models\\Table.gltf");
    const AssetId b = AssetId::FromPath(AssetType::Mesh, "./models/./table.gltf");
    const AssetId c = AssetId::FromPath(AssetType::Texture, "models/table.gltf");
    EXPECT_TRUE(a.IsValid());
    EXPECT_EQ(a, b);
    EXPECT_NE(a, c);
    EXPECT_EQ(a.GetType(), AssetType::Mesh);
    EXPECT_EQ(AssetTypeFromString(AssetTypeToString(AssetType::Material)), AssetType::Material);
    EXPECT_FALSE(AssetId::FromPath(AssetType::Unknown, "a").IsValid());
    EXPECT_FALSE(AssetId::FromPath(AssetType::Mesh, "").IsValid());
    EXPECT_EQ(CanonicalizeAssetPath("a/b/../c//d"), "a/c/d");
    EXPECT_EQ(CanonicalizeAssetPath("BUILTIN://Cube"), "builtin://cube");
    EXPECT_EQ(AssetId::FromPath(AssetType::Mesh, "BUILTIN://Cube"),
        AssetId::FromPath(AssetType::Mesh, "builtin://cube"));
}

TEST(AssetManagerTests, RegisterImportCacheAndReferenceCounting)
{
    AssetManager manager;
    const AssetId id = AssetId::FromPath(AssetType::Texture, "textures/checker.png");
    EXPECT_FALSE(manager.Load<ImportedTextureData>(AssetType::Texture, "textures/checker.png"));

    bool importerCalled = false;
    manager.RegisterImporter(AssetType::Texture, [&](const std::string& path)
    {
        importerCalled = true;
        EXPECT_EQ(path, "textures/checker.png");
        auto data = std::make_shared<ImportedTextureData>();
        data->Width = 4;
        data->Height = 4;
        data->RGBA.assign(64, 255);
        return std::static_pointer_cast<void>(data);
    });

    auto texture = manager.Load<ImportedTextureData>(AssetType::Texture, "textures/checker.png");
    ASSERT_NE(texture, nullptr);
    EXPECT_TRUE(importerCalled);
    EXPECT_EQ(texture->Width, 4u);
    EXPECT_EQ(manager.Find(id)->Origin, AssetOrigin::Imported);
    EXPECT_NE(manager.Load<ImportedTextureData>(AssetType::Texture, "textures/checker.png"), nullptr);
    EXPECT_EQ(manager.GetLoadedCount(), 1u);

    EXPECT_TRUE(manager.AddRef(id));
    EXPECT_TRUE(manager.AddRef(id));
    EXPECT_EQ(manager.Find(id)->RefCount, 2u);
    EXPECT_TRUE(manager.Release(id));
    EXPECT_EQ(manager.UnloadUnused(), 0u);
    EXPECT_TRUE(manager.Release(id));
    EXPECT_EQ(manager.UnloadUnused(), 1u);
    EXPECT_EQ(manager.Find(id)->Origin, AssetOrigin::Source);
    EXPECT_EQ(manager.GetLoadedCount(), 0u);

    auto asyncTexture = manager.LoadAsync<ImportedTextureData>(
        AssetType::Texture, "textures/checker.png").get();
    ASSERT_NE(asyncTexture, nullptr);
    EXPECT_EQ(asyncTexture->Width, 4u);
}

TEST(AssetManagerTests, RejectsInconsistentIdentityAndHashCollision)
{
    AssetManager manager;
    const AssetId id = AssetId::FromPath(AssetType::Mesh, "models/a.gltf");
    EXPECT_FALSE(manager.Register(id, "models/b.gltf", AssetOrigin::Source, nullptr,
        std::type_index(typeid(void))));
    EXPECT_TRUE(manager.Register(id, "models/a.gltf", AssetOrigin::Source, nullptr,
        std::type_index(typeid(void))));
    EXPECT_EQ(manager.FindByPath(AssetType::Mesh, "MODELS/A.GLTF")->Id, id);
    EXPECT_EQ(manager.GetRecordCount(), 1u);
}

TEST(ComponentTests, DensePoolAddGetRemoveAndGenerationSafety)
{
    World world;
    Entity a = world.CreateEntity("A");
    Entity b = world.CreateEntity("B");
    Entity c = world.CreateEntity("C");

    world.AddComponent<MeshRendererComponent>(a.GetId()).SubmeshIndex = 11;
    world.AddComponent<MeshRendererComponent>(b.GetId()).SubmeshIndex = 22;
    world.AddComponent<MeshRendererComponent>(c.GetId()).SubmeshIndex = 33;
    EXPECT_EQ(world.GetComponentCount<MeshRendererComponent>(), 3u);

    EXPECT_TRUE(world.RemoveComponent<MeshRendererComponent>(b.GetId()));
    EXPECT_FALSE(world.HasComponent<MeshRendererComponent>(b.GetId()));
    EXPECT_EQ(world.GetComponentCount<MeshRendererComponent>(), 2u);
    EXPECT_EQ(world.GetComponent<MeshRendererComponent>(a.GetId())->SubmeshIndex, 11);
    EXPECT_EQ(world.GetComponent<MeshRendererComponent>(c.GetId())->SubmeshIndex, 33);

    EXPECT_TRUE(world.DestroyEntity(a.GetId()));
    EXPECT_FALSE(world.HasComponent<MeshRendererComponent>(a.GetId()));
    Entity recycled = world.CreateEntity("Recycled");
    EXPECT_EQ(recycled.GetId().GetIndex(), a.GetId().GetIndex());
    EXPECT_NE(recycled.GetId().GetGeneration(), a.GetId().GetGeneration());
    EXPECT_FALSE(world.HasComponent<MeshRendererComponent>(recycled.GetId()))
        << "Stale component must not appear on a recycled entity";

    world.AddComponent<CameraComponent>(recycled.GetId()).NearPlane = 0.5f;
    EXPECT_EQ(world.GetComponentCount<CameraComponent>(), 1u);
    EXPECT_EQ(world.GetComponent<CameraComponent>(recycled.GetId())->NearPlane, 0.5f);

    world.Clear();
    EXPECT_EQ(world.GetComponentCount<MeshRendererComponent>(), 0u);
    EXPECT_EQ(world.GetComponentCount<CameraComponent>(), 0u);
}

TEST(TransformHierarchyTests, ParentCompositionCycleRejectionAndDetach)
{
    World world;
    Entity root = world.CreateEntity("Root");
    Entity child = world.CreateEntity("Child");
    Entity grandchild = world.CreateEntity("Grandchild");

    auto& rt = world.AddComponent<TransformComponent>(root.GetId());
    rt.Position = { 10.0f, 0.0f, 0.0f };
    auto& ct = world.AddComponent<TransformComponent>(child.GetId());
    ct.Position = { 0.0f, 5.0f, 0.0f };
    auto& gt = world.AddComponent<TransformComponent>(grandchild.GetId());
    gt.Position = { 0.0f, 0.0f, 2.0f };

    EXPECT_TRUE(world.SetParent(child.GetId(), root.GetId()));
    EXPECT_TRUE(world.SetParent(grandchild.GetId(), child.GetId()));
    EXPECT_FALSE(world.SetParent(root.GetId(), grandchild.GetId()))
        << "Parenting an ancestor under its descendant must be rejected";
    EXPECT_EQ(world.GetParent(root.GetId()), EntityId::Invalid());

    world.UpdateTransforms();
    EXPECT_NEAR(gt.WorldMatrix.At(3, 0), 10.0f, 1e-5f);
    EXPECT_NEAR(gt.WorldMatrix.At(3, 1), 5.0f, 1e-5f);
    EXPECT_NEAR(gt.WorldMatrix.At(3, 2), 2.0f, 1e-5f);

    world.DestroyEntity(root.GetId());
    EXPECT_EQ(world.GetParent(child.GetId()), EntityId::Invalid());
    world.UpdateTransforms();
    // Re-fetch: dense pool swap-remove during DestroyEntity invalidates old refs.
    const auto* childAfter = world.GetComponent<TransformComponent>(child.GetId());
    ASSERT_NE(childAfter, nullptr);
    EXPECT_NEAR(childAfter->WorldMatrix.At(3, 0), 0.0f, 1e-5f);
    EXPECT_NEAR(childAfter->WorldMatrix.At(3, 1), 5.0f, 1e-5f);
}

TEST(TransformHierarchyTests, CustomLocalMatrixAndRotationComposition)
{
    World world;
    Entity parent = world.CreateEntity("Parent");
    Entity child = world.CreateEntity("Child");
    auto& pt = world.AddComponent<TransformComponent>(parent.GetId());
    pt.Rotation = { 0.0f, -Math::kHalfPi, 0.0f }; // +X maps to +Z
    auto& ct = world.AddComponent<TransformComponent>(child.GetId());
    ct.UseCustomLocalMatrix = true;
    ct.CustomLocalMatrix = Math::Matrix4x4::Translation(2.0f, 0.0f, 0.0f);
    world.SetParent(child.GetId(), parent.GetId());
    world.UpdateTransforms();
    EXPECT_NEAR(ct.WorldMatrix.At(3, 2), 2.0f, 1e-4f);
    EXPECT_NEAR(ct.WorldMatrix.At(3, 0), 0.0f, 1e-4f);
}

TEST(SceneSerializerTests, JsonRoundtripPreservesHierarchyComponentsAndAssets)
{
    World source;
    AssetManager sourceAssets;
    PopulateDemoWorld(source, sourceAssets);

    std::string json;
    std::string error;
    ASSERT_TRUE(SceneSerializer::SaveToString(source, &sourceAssets, "Demo", json, error)) << error;

    World loaded;
    AssetManager loadedAssets;
    ASSERT_TRUE(SceneSerializer::LoadFromString(loaded, &loadedAssets, json, error)) << error;

    EXPECT_EQ(loaded.GetEntityCount(), 3u);
    EXPECT_EQ(loaded.GetComponentCount<TransformComponent>(), 3u);
    EXPECT_EQ(loaded.GetComponentCount<MeshRendererComponent>(), 1u);
    EXPECT_EQ(loaded.GetComponentCount<CameraComponent>(), 1u);
    EXPECT_EQ(loaded.GetComponentCount<LightComponent>(), 1u);

    Entity root = loaded.FindEntityByName("Root");
    Entity child = loaded.FindEntityByName("Child");
    Entity sun = loaded.FindEntityByName("Sun");
    ASSERT_TRUE(root.IsValid());
    ASSERT_TRUE(child.IsValid());
    ASSERT_TRUE(sun.IsValid());
    EXPECT_EQ(loaded.GetParent(child.GetId()), root.GetId());

    const auto* rootTransform = loaded.GetComponent<TransformComponent>(root.GetId());
    ASSERT_NE(rootTransform, nullptr);
    EXPECT_NEAR(rootTransform->Position.X, 1.0f, 1e-5f);
    EXPECT_NEAR(rootTransform->Rotation.Y, 0.5f, 1e-5f);
    EXPECT_NEAR(rootTransform->Scale.X, 2.0f, 1e-5f);

    const auto* mesh = loaded.GetComponent<MeshRendererComponent>(child.GetId());
    ASSERT_NE(mesh, nullptr);
    EXPECT_EQ(mesh->MeshAsset, AssetId::FromPath(AssetType::Mesh, "models/table.gltf"));
    EXPECT_EQ(mesh->MaterialAsset, AssetId::FromPath(AssetType::Material, "materials/wood.json"));
    EXPECT_FALSE(mesh->CastShadow);
    EXPECT_EQ(mesh->SubmeshIndex, 2);

    const auto* camera = loaded.GetComponent<CameraComponent>(root.GetId());
    ASSERT_NE(camera, nullptr);
    EXPECT_NEAR(camera->FieldOfViewY, 0.9f, 1e-5f);
    EXPECT_NEAR(camera->FarPlane, 500.0f, 1e-5f);

    const auto* light = loaded.GetComponent<LightComponent>(sun.GetId());
    ASSERT_NE(light, nullptr);
    EXPECT_EQ(light->LightType, LightComponent::Type::Directional);
    EXPECT_NEAR(light->Intensity, 3.5f, 1e-5f);

    const auto* material = loadedAssets.FindByPath(AssetType::Material, "materials/wood.json");
    ASSERT_NE(material, nullptr);
    ASSERT_NE(material->Data, nullptr);
    const auto* runtimeMaterial = static_cast<const MaterialResource*>(material->Data.get());
    EXPECT_EQ(runtimeMaterial->Name, "Wood");
    EXPECT_NEAR(runtimeMaterial->BaseColor.X, 0.6f, 1e-5f);

    // Re-saving the loaded scene must reproduce the same component content.
    std::string json2;
    ASSERT_TRUE(SceneSerializer::SaveToString(loaded, &loadedAssets, "Demo", json2, error)) << error;
    EXPECT_EQ(json2, json);
}

TEST(SceneSerializerTests, FileSaveAndLoadPlusMalformedJson)
{
    const std::filesystem::path path = "Build/Temp/Stage6SceneSerializerTest.scene.json";
    std::filesystem::create_directories(path.parent_path());

    World source;
    AssetManager assets;
    PopulateDemoWorld(source, assets);
    std::string error;
    ASSERT_TRUE(SceneSerializer::SaveToFile(source, &assets, "FileDemo", path, error)) << error;

    World loaded;
    AssetManager loadedAssets;
    ASSERT_TRUE(SceneSerializer::LoadFromFile(loaded, &loadedAssets, path, error)) << error;
    EXPECT_EQ(loaded.GetEntityCount(), 3u);
    EXPECT_EQ(loaded.FindEntityByName("Child").GetName(), "Child");

    std::string badError;
    EXPECT_FALSE(SceneSerializer::LoadFromString(loaded, nullptr, "{ not json", badError));
    EXPECT_FALSE(badError.empty());
    EXPECT_FALSE(SceneSerializer::LoadFromString(loaded, nullptr, R"({"version":99})", badError));
}

TEST(GLTFImporterTests, ImportsMinimalGltfGeometryMaterialAndHierarchy)
{
    auto scene = GLTFImporter::ImportFromMemory(kMinimalGlTF, ".gltf");
    ASSERT_NE(scene, nullptr);
    ASSERT_EQ(scene->Meshes.size(), 1u);
    ASSERT_GE(scene->Materials.size(), 1u);
    ASSERT_EQ(scene->Nodes.size(), 2u);

    const auto& mesh = scene->Meshes[0];
    EXPECT_EQ(mesh.Vertices.size(), 3u);
    EXPECT_EQ(mesh.Indices.size(), 6u);
    ASSERT_EQ(mesh.Submeshes.size(), 1u);
    EXPECT_EQ(mesh.Submeshes[0].IndexCount, 6u);
    EXPECT_EQ(mesh.Submeshes[0].MaterialIndex, 0u);
    bool foundUnitX = false;
    bool foundUnitY = false;
    for (const auto& vertex : mesh.Vertices)
    {
        if (std::fabs(vertex.Position.X - 1.0f) < 1e-5f) foundUnitX = true;
        if (std::fabs(vertex.Position.Y - 1.0f) < 1e-5f) foundUnitY = true;
    }
    EXPECT_TRUE(foundUnitX) << "Imported mesh must contain (1,0,0)";
    EXPECT_TRUE(foundUnitY) << "Imported mesh must contain (0,1,0)";

    const ImportedMaterialData* redMaterial = nullptr;
    for (const auto& candidate : scene->Materials)
    {
        if (candidate.Name == "Red") redMaterial = &candidate;
    }
    ASSERT_NE(redMaterial, nullptr);
    EXPECT_NEAR(redMaterial->BaseColorFactor.X, 1.0f, 1e-5f);
    EXPECT_NEAR(redMaterial->MetallicFactor, 0.25f, 1e-5f);
    EXPECT_NEAR(redMaterial->RoughnessFactor, 0.75f, 1e-5f);

    EXPECT_EQ(scene->Nodes[0].ParentIndex, -1);
    EXPECT_EQ(scene->Nodes[0].MeshIndex, 0);
    EXPECT_EQ(scene->Nodes[1].ParentIndex, 0);
}

TEST(TextureImporterTests, DecodesPngToRGBA8)
{
    const std::vector<uint8_t> bytes = DecodeBase64(kTestPngBase64);
    ASSERT_FALSE(bytes.empty());
    auto texture = TextureImporter::ImportFromMemory(bytes.data(), bytes.size(), ".png");
    ASSERT_NE(texture, nullptr);
    EXPECT_EQ(texture->Width, 2u);
    EXPECT_EQ(texture->Height, 2u);
    ASSERT_EQ(texture->RGBA.size(), 16u);
    EXPECT_EQ(texture->RGBA[0], 255);
    EXPECT_EQ(texture->RGBA[1], 0);
    EXPECT_EQ(texture->RGBA[2], 0);
    EXPECT_EQ(texture->RGBA[3], 255);
    EXPECT_EQ(texture->RGBA[4], 0);
    EXPECT_EQ(texture->RGBA[5], 255);
    EXPECT_EQ(texture->RGBA[8], 0);
    EXPECT_EQ(texture->RGBA[9], 0);
    EXPECT_EQ(texture->RGBA[10], 255);
    EXPECT_EQ(texture->RGBA[12], 255);
    EXPECT_EQ(texture->RGBA[13], 255);
    EXPECT_EQ(texture->RGBA[14], 255);
}
