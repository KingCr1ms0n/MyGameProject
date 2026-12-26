#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "Platform/Windows/Win32Window.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/SceneRenderer.h"
#include "RenderProbe.h"
#include "Resource/Asset/AssetManager.h"
#include "Resource/Asset/AssetTypes.h"
#include "Resource/Import/DefaultImporters.h"
#include "Resource/Import/TextureImporter.h"
#include "Scene/Component/MeshRendererComponent.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"

namespace
{

using namespace Aether;
using namespace Aether::RHI;
using namespace Aether::Renderer;
using namespace Aether::Resource;
using namespace Aether::Scene;
using namespace Aether::Scene::Serialization;
using namespace Aether::Test;

constexpr float kClearColor[4] = { 0.04f, 0.06f, 0.10f, 1.0f };

std::filesystem::path FindProjectRoot()
{
    const std::vector<std::filesystem::path> candidates = {
        std::filesystem::current_path(),
        std::filesystem::current_path().parent_path(),
        std::filesystem::current_path().parent_path().parent_path(),
        std::filesystem::current_path().parent_path().parent_path().parent_path()
    };
    for (const auto& candidate : candidates)
    {
        if (std::filesystem::exists(candidate / "Content/Scenes/Stage6Demo.scene.json"))
        {
            return candidate;
        }
    }
    return {};
}

struct Stage6Harness
{
    Win32Window Window;
    std::unique_ptr<RHIDevice> Device;
    RHIContext Context;
    Aether::Renderer::Renderer EngineRenderer;
    SceneRenderer SceneView;
    AssetManager Assets;
    World GameWorld;
    std::unique_ptr<RHIFence> UploadFence;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Stage 6 Integration Test", 256, 256))
        {
            return false;
        }
        Window.Show();
        Device = RHICreateDevice(RHIBackend::D3D12);
        if (!Device || !Context.Initialize(*Device, Window.GetHandle(), 256, 256))
        {
            return false;
        }
        if (!EngineRenderer.Initialize(*Device, Context, AETHER_BASIC_SHADER_PATH))
        {
            return false;
        }
        UploadFence = Device->CreateFence();
        Assets.SetRootDirectory(FindProjectRoot() / "Content");
        RegisterDefaultImporters(Assets);
        std::string error;
        if (!SceneSerializer::LoadFromFile(
                GameWorld, &Assets, FindProjectRoot() / "Content/Scenes/Stage6Demo.scene.json", error))
        {
            return false;
        }
        if (!SceneView.Initialize(*Device, *Context.GetQueue(), *UploadFence,
                EngineRenderer, Assets, RHIFormat::R8G8B8A8_UNORM))
        {
            return false;
        }
        return SceneView.SyncWorld(GameWorld);
    }

    void Shutdown()
    {
        EngineRenderer.Shutdown();
        SceneView.Shutdown();
        Context.Shutdown();
        Device.reset();
        Window.Shutdown();
    }
};

PixelImage RenderSceneFrame(
    Stage6Harness& harness, World& world, SceneRenderer& view, RenderProbe& probe)
{
    SceneFrameData frame;
    view.BuildFrame(world, frame);
    Camera camera;
    camera.Position = frame.HasActiveCamera
        ? frame.CameraPosition : Math::Vector3(0.0f, 0.0f, -8.5f);
    camera.LookAt(camera.Position + (frame.HasActiveCamera
        ? frame.CameraForward : Math::Vector3(0.0f, 0.0f, 1.0f)));
    camera.FovY = Math::DegreesToRadians(60.0f);
    camera.SetAspect(1.0f);
    harness.EngineRenderer.RenderFrameToTarget(
        probe.Target(), camera, frame.Items, kClearColor,
        frame.LightDirection, frame.LightColor, frame.AmbientLight, frame.LocalLights);
    return probe.ReadPixels(harness.Context.GetFrameCount());
}

TEST(Stage6SceneIntegration, ImportedGltfModelAndMaterialsRenderFromSceneFile)
{
    Stage6Harness harness;
    ASSERT_TRUE(harness.Initialize());
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), 256, 256);
    ASSERT_TRUE(probe.IsValid());

    EXPECT_EQ(harness.GameWorld.GetEntityCount(), 10u);
    EXPECT_EQ(harness.GameWorld.GetComponentCount<MeshRendererComponent>(), 6u);
    EXPECT_GE(harness.SceneView.GetUploadedMeshCount(), 1u);
    EXPECT_GE(harness.SceneView.GetUploadedMaterialCount(), 6u);

    const PixelImage image = RenderSceneFrame(harness, harness.GameWorld, harness.SceneView, probe);

    const AssetRecord* textureRecord = harness.Assets.FindByPath(
        AssetType::Texture, "textures/ridgednormal.png");
    ASSERT_NE(textureRecord, nullptr);
    ASSERT_NE(textureRecord->Data, nullptr);
    EXPECT_EQ(textureRecord->DataType, std::type_index(typeid(ImportedTextureData)));
    const auto* importedTexture = static_cast<const ImportedTextureData*>(textureRecord->Data.get());
    EXPECT_EQ(importedTexture->Width, 64u);
    EXPECT_EQ(importedTexture->Height, 64u);
    uint32_t nonClearPixels = 0;
    uint32_t reddishPixels = 0;
    uint32_t greenishPixels = 0;
    for (uint32_t y = 0; y < image.Height(); ++y)
    {
        for (uint32_t x = 0; x < image.Width(); ++x)
        {
            const Pixel p = image.At(x, y);
            if (p.R > 20 || p.G > 20 || p.B > 20)
            {
                ++nonClearPixels;
            }
            if (p.R > p.G + 20 && p.R > p.B + 20) ++reddishPixels;
            if (p.G > p.R + 15 && p.G > p.B + 5) ++greenishPixels;
        }
    }
    EXPECT_GT(nonClearPixels, 10000u)
        << "Scene geometry must cover a substantial part of the viewport";
    EXPECT_GT(reddishPixels, 500u)
        << "Material baseColorFactor from the scene file must tint the spheres";
    EXPECT_GT(greenishPixels, 100u)
        << "The glTF-imported pyramid must render with its emerald material";

    harness.Shutdown();
}

TEST(Stage6SceneIntegration, SaveReloadAndEntityToggleAffectPixelsDeterministically)
{
    Stage6Harness harness;
    ASSERT_TRUE(harness.Initialize());
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), 256, 256);
    ASSERT_TRUE(probe.IsValid());

    const PixelImage before = RenderSceneFrame(
        harness, harness.GameWorld, harness.SceneView, probe);

    std::string json;
    std::string error;
    ASSERT_TRUE(SceneSerializer::SaveToString(
        harness.GameWorld, &harness.Assets, "Roundtrip", json, error)) << error;

    World reloaded;
    AssetManager reloadedAssets;
    reloadedAssets.SetRootDirectory(FindProjectRoot() / "Content");
    RegisterDefaultImporters(reloadedAssets);
    ASSERT_TRUE(SceneSerializer::LoadFromString(reloaded, &reloadedAssets, json, error)) << error;
    SceneRenderer reloadedView;
    ASSERT_TRUE(reloadedView.Initialize(*harness.Device, *harness.Context.GetQueue(),
        *harness.UploadFence, harness.EngineRenderer, reloadedAssets, RHIFormat::R8G8B8A8_UNORM));
    ASSERT_TRUE(reloadedView.SyncWorld(reloaded));

    const PixelImage after = RenderSceneFrame(harness, reloaded, reloadedView, probe);
    EXPECT_EQ(CountDifferentPixels(before, after), 0u)
        << "Saved and reloaded scene must render identical pixels";

    Entity pyramid = reloaded.FindEntityByName("ImportedPyramid");
    ASSERT_TRUE(pyramid.IsValid());
    auto* renderer = reloaded.GetComponent<MeshRendererComponent>(pyramid.GetId());
    ASSERT_NE(renderer, nullptr);
    renderer->Visible = false;
    const PixelImage hidden = RenderSceneFrame(harness, reloaded, reloadedView, probe);
    EXPECT_GT(CountDifferentPixels(after, hidden), 20u)
        << "Toggling an entity's MeshRendererComponent must change the rendered frame";

    reloadedView.Shutdown();
    harness.Shutdown();
}

} // namespace
