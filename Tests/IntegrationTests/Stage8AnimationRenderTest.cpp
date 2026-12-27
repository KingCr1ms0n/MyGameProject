#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "Core/Math/MathUtils.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/AnimationSystem.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/SceneRenderer.h"
#include "Renderer/Texture/EnvironmentMap.h"
#include "RenderProbe.h"
#include "Resource/Asset/AssetManager.h"
#include "Resource/Import/DefaultImporters.h"
#include "Scene/Component/AnimationComponent.h"
#include "Scene/World.h"

namespace
{

using namespace Aether;
using namespace Aether::Math;
using namespace Aether::RHI;
using namespace Aether::Renderer;
using namespace Aether::Resource;
using namespace Aether::Scene;
using namespace Aether::Test;

constexpr float kClearColor[4] = { 0.04f, 0.06f, 0.10f, 1.0f };

std::filesystem::path FindContentRoot()
{
    const std::vector<std::filesystem::path> candidates = {
        std::filesystem::current_path(),
        std::filesystem::current_path().parent_path(),
        std::filesystem::current_path().parent_path().parent_path(),
        std::filesystem::current_path().parent_path().parent_path().parent_path()
    };
    for (const auto& candidate : candidates)
    {
        if (std::filesystem::exists(candidate / "Content/Models/AnimatedBanner.gltf"))
        {
            return candidate;
        }
    }
    return {};
}

struct AnimatedBannerHarness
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
    AnimationSystem Animations;
    std::unique_ptr<RenderProbe> Probe;
    Camera ViewCamera;
    SceneFrameData Frame;

    bool Initialize()
    {
        const std::filesystem::path root = FindContentRoot();
        if (root.empty() || !Window.Initialize(L"AetherEngine Stage 8 Animation Test", 256, 256))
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
        const std::vector<uint16_t> skyPixels = EnvironmentMap::CreateProceduralSky(64, {});
        if (!UploadFence || !Sky.Initialize(*Device, *Context.GetQueue(), *UploadFence,
                64, skyPixels.data(), skyPixels.size(), "Stage8BannerSky") ||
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
        if (!Animations.Initialize(*Device, *Context.GetQueue(), *UploadFence, Assets, SceneView))
        {
            return false;
        }
        Probe = std::make_unique<RenderProbe>(
            *Device, *Context.GetQueue(), 256, 256, kClearColor);
        if (!Probe || !Probe->IsValid())
        {
            return false;
        }
        ViewCamera.Position = { 0.8f, 2.4f, -5.2f };
        ViewCamera.LookAt({ 0.8f, 2.3f, 0.0f });
        ViewCamera.FovY = DegreesToRadians(50.0f);
        ViewCamera.SetAspect(1.0f);
        return true;
    }

    bool LoadBanner()
    {
        std::string error;
        if (!SceneRenderer::PopulateGltfScene(
                "models/animatedbanner.gltf", GameWorld, Assets, error))
        {
            return false;
        }
        if (!SceneView.SyncWorld(GameWorld) ||
            !Animations.RegisterImportedScene("models/animatedbanner.gltf", GameWorld) ||
            !Animations.SyncWorld(GameWorld))
        {
            return false;
        }
        Animations.Tick(0.0f, GameWorld);
        return SceneView.BuildFrame(GameWorld, Frame) && !Frame.Items.empty();
    }

    PixelImage Render()
    {
        EngineRenderer.RenderFrameToTarget(
            Probe->Target(), ViewCamera, Frame.Items, kClearColor,
            Frame.LightDirection, Frame.LightColor, Frame.AmbientLight, Frame.LocalLights);
        return Probe->ReadPixels(Context.GetFrameCount());
    }

    void Shutdown()
    {
        Probe.reset();
        Animations.Shutdown();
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

TEST(Stage8AnimationRenderTest, SkinnedGltfBannerAnimatesAndBlendsClipsOnGPU)
{
    AnimatedBannerHarness harness;
    ASSERT_TRUE(harness.Initialize());
    ASSERT_TRUE(harness.LoadBanner());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();
    EXPECT_GE(harness.Animations.GetControllerCount(), 1u);
    EXPECT_GE(harness.Animations.GetSkinnedMeshCount(), 1u);

    const PixelImage restFrame = harness.Render();
    // Advance to the Breeze clip's maximum tip rotation.
    harness.Animations.Tick(0.25f, harness.GameWorld);
    ASSERT_TRUE(harness.SceneView.BuildFrame(harness.GameWorld, harness.Frame));
    const PixelImage bentFrame = harness.Render();
    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    EXPECT_GT(CountDifferentPixels(restFrame, bentFrame), 40u);

    // Cross-fade from Calm to Breeze and keep rendering; vertex-buffer
    // re-uploads must remain fence-safe across frames.
    for (const auto& entity : harness.GameWorld.GetEntities())
    {
        if (auto controller = harness.Animations.GetController(entity.GetId()))
        {
            ASSERT_TRUE(controller->Play(1, 0.4f));
        }
    }
    for (uint32_t i = 0; i < 10; ++i)
    {
        harness.Animations.Tick(0.05f, harness.GameWorld);
        ASSERT_TRUE(harness.SceneView.BuildFrame(harness.GameWorld, harness.Frame));
        (void)harness.Render();
    }
    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    harness.Shutdown();
}

} // namespace
