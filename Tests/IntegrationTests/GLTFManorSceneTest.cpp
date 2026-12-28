#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "Core/Math/MathUtils.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/SceneRenderer.h"
#include "Renderer/Texture/EnvironmentMap.h"
#include "RenderProbe.h"
#include "Resource/Asset/AssetManager.h"
#include "Resource/Import/DefaultImporters.h"
#include "Resource/Material/MaterialResource.h"
#include "Scene/Component/AnimationComponent.h"
#include "Scene/Component/AudioListenerComponent.h"
#include "Scene/Component/AudioSourceComponent.h"
#include "Scene/Component/PhysicsComponent.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "Scene/World.h"

namespace
{

using namespace Aether;
using namespace Aether::Math;
using namespace Aether::RHI;
using namespace Aether::Renderer;
using namespace Aether::Resource;
using namespace Aether::Scene;
using namespace Aether::Scene::Serialization;
using namespace Aether::Test;

constexpr float kClearColor[4] = { 0.04f, 0.06f, 0.10f, 1.0f };

std::filesystem::path FindManorRoot()
{
    const std::vector<std::filesystem::path> candidates = {
        std::filesystem::current_path(),
        std::filesystem::current_path().parent_path(),
        std::filesystem::current_path().parent_path().parent_path(),
        std::filesystem::current_path().parent_path().parent_path().parent_path()
    };
    for (const auto& candidate : candidates)
    {
        if (std::filesystem::exists(candidate / "Content/Models/ManorEstate.gltf"))
        {
            return candidate;
        }
    }
    return {};
}

struct GLTFManorHarness
{
    Win32Window Window;
    std::unique_ptr<RHIDevice> Device;
    RHIContext Context;
    Aether::Renderer::Renderer EngineRenderer;
    EnvironmentMap Sky;
    std::unique_ptr<RHIFence> UploadFence;
    AssetManager Assets;
    World GameWorld;
    SceneRenderer SceneView;
    std::unique_ptr<RenderProbe> Probe;
    Camera ViewCamera;
    SceneFrameData Frame;

    bool Initialize()
    {
        const std::filesystem::path root = FindManorRoot();
        if (root.empty() || !Window.Initialize(L"AetherEngine glTF Manor Test", 256, 256))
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
        EnvironmentMap::SkyParams skyParams{};
        skyParams.SunDirection = { 0.5000f, 0.6634f, -0.5567f };
        const std::vector<uint16_t> skyPixels =
            EnvironmentMap::CreateProceduralSky(128, skyParams);
        if (!UploadFence || !Sky.Initialize(*Device, *Context.GetQueue(), *UploadFence,
                128, skyPixels.data(), skyPixels.size(), "GLTFManorTestSky") ||
            !EngineRenderer.SetEnvironmentMap(&Sky))
        {
            return false;
        }
        Assets.SetRootDirectory(root / "Content");
        RegisterDefaultImporters(Assets);
        if (!SceneView.Initialize(*Device, *Context.GetQueue(), *UploadFence,
                EngineRenderer, Assets, RHIFormat::R8G8B8A8_UNORM))
        {
            return false;
        }
        Probe = std::make_unique<RenderProbe>(
            *Device, *Context.GetQueue(), 256, 256, kClearColor);
        if (!Probe || !Probe->IsValid())
        {
            return false;
        }

        Stage7Config config;
        config.DeferredEnabled = true;
        config.HDREnabled = true;
        config.SSAOEnabled = true;
        config.BloomEnabled = true;
        config.ToneMappingEnabled = true;
        config.ToneMappingMode = 1;
        // TAA keeps cross-frame history; disable it for byte-exact scene
        // serialization round-trip pixel comparisons.
        config.TAAEnabled = false;
        EngineRenderer.SetStage7Config(config);

        ViewCamera.Position = { 0.0f, 3.6f, -18.0f };
        ViewCamera.LookAt({ 0.0f, 4.0f, 1.0f });
        ViewCamera.FovY = DegreesToRadians(60.0f);
        ViewCamera.SetAspect(1.0f);
        return true;
    }

    bool LoadSceneFile()
    {
        std::string error;
        if (!SceneSerializer::LoadFromFile(
                GameWorld, &Assets, FindManorRoot() / "Content/Scenes/ManorEstate.scene.json", error))
        {
            return false;
        }
        if (!SceneView.SyncWorld(GameWorld))
        {
            return false;
        }
        SceneView.BuildFrame(GameWorld, Frame);
        if (Frame.HasActiveCamera)
        {
            ViewCamera.Position = Frame.CameraPosition;
            ViewCamera.LookAt(Frame.CameraPosition + Frame.CameraForward);
        }
        return !Frame.Items.empty();
    }

    PixelImage RenderTwice()
    {
        // Several frames let TAA history converge before pixel comparison.
        for (uint32_t i = 0; i < 6; ++i)
        {
            EngineRenderer.RenderFrameToTarget(
                Probe->Target(), ViewCamera, Frame.Items, kClearColor,
                Frame.LightDirection, Frame.LightColor, Frame.AmbientLight, Frame.LocalLights);
        }
        return Probe->ReadPixels(Context.GetFrameCount());
    }

    void Shutdown()
    {
        Probe.reset();
        EngineRenderer.Shutdown();
        SceneView.Shutdown();
        Sky.Shutdown();
        GameWorld.Clear();
        Assets.Clear();
        UploadFence.reset();
        Context.Shutdown();
        Device.reset();
        Window.Shutdown();
    }
};

uint32_t CountNonClear(const PixelImage& image)
{
    uint32_t count = 0;
    for (uint32_t y = 0; y < image.Height(); ++y)
    {
        for (uint32_t x = 0; x < image.Width(); ++x)
        {
            const Pixel p = image.At(x, y);
            if (p.R > 20 || p.G > 20 || p.B > 20) ++count;
        }
    }
    return count;
}

TEST(GLTFManorSceneTest, RealGlTFManorRendersThroughAssetManagerAndSceneSerializer)
{
    GLTFManorHarness harness;
    ASSERT_TRUE(harness.Initialize());
    ASSERT_TRUE(harness.LoadSceneFile());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    // 9 manor submeshes + 2 animated banner meshes; 9 manor PBR materials +
    // 2 banner materials; 3 courtyard rigid-body spheres.
    EXPECT_EQ(harness.SceneView.GetUploadedMeshCount(), 11u);
    EXPECT_EQ(harness.SceneView.GetUploadedMaterialCount(), 11u);
    EXPECT_EQ(harness.Frame.Items.size(), 14u);
    EXPECT_EQ(harness.GameWorld.GetEntityCount(), 45u);
    EXPECT_GE(harness.GameWorld.GetComponentCount<PhysicsComponent>(), 6u);
    EXPECT_GE(harness.GameWorld.GetComponentCount<AudioSourceComponent>(), 4u);
    EXPECT_EQ(harness.GameWorld.GetComponentCount<AudioListenerComponent>(), 1u);
    EXPECT_GE(harness.GameWorld.GetComponentCount<AnimationComponent>(), 1u);

    const PixelImage image = harness.RenderTwice();
    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    EXPECT_GT(CountNonClear(image), 10000u);
    uint32_t brightWarm = 0;
    for (uint32_t y = 0; y < image.Height(); ++y)
    {
        for (uint32_t x = 0; x < image.Width(); ++x)
        {
            const Pixel p = image.At(x, y);
            if (p.R > 110 && p.R >= p.B) ++brightWarm;
        }
    }
    EXPECT_GT(brightWarm, 200u);

    // Serialize the populated world and reload it into fresh ECS/asset instances.
    std::string json;
    std::string error;
    ASSERT_TRUE(SceneSerializer::SaveToString(
        harness.GameWorld, &harness.Assets, "ManorEstateRoundTrip", json, error)) << error;

    AssetManager reloadedAssets;
    reloadedAssets.SetRootDirectory(FindManorRoot() / "Content");
    RegisterDefaultImporters(reloadedAssets);
    World reloadedWorld;
    ASSERT_TRUE(SceneSerializer::LoadFromString(reloadedWorld, &reloadedAssets, json, error)) << error;

    SceneRenderer reloadedView;
    ASSERT_TRUE(reloadedView.Initialize(*harness.Device, *harness.Context.GetQueue(),
        *harness.UploadFence, harness.EngineRenderer, reloadedAssets, RHIFormat::R8G8B8A8_UNORM));
    ASSERT_TRUE(reloadedView.SyncWorld(reloadedWorld));
    SceneFrameData reloadedFrame;
    ASSERT_TRUE(reloadedView.BuildFrame(reloadedWorld, reloadedFrame));
    ASSERT_EQ(reloadedFrame.Items.size(), harness.Frame.Items.size());
    EXPECT_EQ(reloadedWorld.GetComponentCount<PhysicsComponent>(),
        harness.GameWorld.GetComponentCount<PhysicsComponent>());
    EXPECT_EQ(reloadedWorld.GetComponentCount<AudioSourceComponent>(),
        harness.GameWorld.GetComponentCount<AudioSourceComponent>());
    EXPECT_EQ(reloadedWorld.GetComponentCount<AnimationComponent>(),
        harness.GameWorld.GetComponentCount<AnimationComponent>());

    harness.Frame = reloadedFrame;
    const PixelImage reloadedImage = harness.RenderTwice();
    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    EXPECT_EQ(CountDifferentPixels(image, reloadedImage), 0u);

    reloadedView.Shutdown();
    reloadedWorld.Clear();
    reloadedAssets.Clear();
    harness.Shutdown();
}

TEST(GLTFManorSceneTest, BaseColorTextureAffectsRenderedPixels)
{
    GLTFManorHarness harness;
    ASSERT_TRUE(harness.Initialize());
    ASSERT_TRUE(harness.LoadSceneFile());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    const PixelImage reference = harness.RenderTwice();
    const auto* record = harness.Assets.FindByPath(
        AssetType::Material, "materials/manorestate_0.json");
    ASSERT_NE(record, nullptr);
    auto material = std::static_pointer_cast<MaterialResource>(record->Data);
    ASSERT_TRUE(material->BaseColorTexture.IsValid());
    material->BaseColorTexture = AssetId::Invalid();

    // Reinitialize SceneRenderer so the cached PBRMaterial is rebuilt without
    // its baseColor map.
    harness.SceneView.Shutdown();
    ASSERT_TRUE(harness.SceneView.Initialize(*harness.Device, *harness.Context.GetQueue(),
        *harness.UploadFence, harness.EngineRenderer, harness.Assets, RHIFormat::R8G8B8A8_UNORM));
    ASSERT_TRUE(harness.SceneView.SyncWorld(harness.GameWorld));
    ASSERT_TRUE(harness.SceneView.BuildFrame(harness.GameWorld, harness.Frame));

    const PixelImage withoutTexture = harness.RenderTwice();
    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    EXPECT_GT(CountDifferentPixels(reference, withoutTexture), 500u);

    harness.Shutdown();
}

TEST(GLTFManorSceneTest, EmbeddedGLBScenePopulatesAndRendersWithEmbeddedTextures)
{
    GLTFManorHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    std::string error;
    ASSERT_TRUE(SceneRenderer::PopulateGltfScene(
        "models/manorestate.glb", harness.GameWorld, harness.Assets, error)) << error;
    EXPECT_GT(harness.GameWorld.GetEntityCount(), 20u);
    ASSERT_TRUE(harness.SceneView.SyncWorld(harness.GameWorld));
    ASSERT_TRUE(harness.SceneView.BuildFrame(harness.GameWorld, harness.Frame));
    EXPECT_EQ(harness.SceneView.GetUploadedMaterialCount(), 9u);

    const PixelImage image = harness.RenderTwice();
    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    EXPECT_GT(CountNonClear(image), 10000u);

    harness.Shutdown();
}

} // namespace
