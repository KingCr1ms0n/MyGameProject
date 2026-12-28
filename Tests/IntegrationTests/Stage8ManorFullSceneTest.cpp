#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "Audio/AudioSystem.h"
#include "Core/Math/MathUtils.h"
#include "Physics/PhysicsWorld.h"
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
#include "Scene/Component/AudioListenerComponent.h"
#include "Scene/Component/AudioSourceComponent.h"
#include "Scene/Component/PhysicsComponent.h"
#include "Scene/Component/TransformComponent.h"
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
        if (std::filesystem::exists(candidate / "Content/Scenes/ManorEstate.scene.json"))
        {
            return candidate;
        }
    }
    return {};
}

struct Stage8ManorHarness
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
    Aether::Audio::AudioSystem Audio;
    Aether::Physics::PhysicsWorld Physics;
    std::unique_ptr<RenderProbe> Probe;
    Camera ViewCamera;
    SceneFrameData Frame;

    bool Initialize()
    {
        const std::filesystem::path root = FindManorRoot();
        if (root.empty() || !Window.Initialize(L"AetherEngine Stage 8 Manor Test", 256, 256))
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
        EngineRenderer.SetShadowsEnabled(false);
        EngineRenderer.SetCascadeShadowsEnabled(false);

        Aether::Renderer::PointLightShadowMapConfig pointShadowConfig;
        pointShadowConfig.FaceResolution = 256;
        EngineRenderer.SetPointLightShadowConfig(pointShadowConfig);
        EngineRenderer.SetPointLightShadowsEnabled(true);

        Aether::Renderer::ContactShadowConfig contactShadowConfig;
        contactShadowConfig.MaxRayDistance = 0.65f;
        contactShadowConfig.Strength = 0.70f;
        EngineRenderer.SetContactShadowConfig(contactShadowConfig);
        EngineRenderer.SetContactShadowsEnabled(true);

        Stage7Config config;
        config.DeferredEnabled = true;
        config.HDREnabled = true;
        config.SSAOEnabled = true;
        config.BloomEnabled = true;
        config.ToneMappingEnabled = true;
        config.ToneMappingMode = 1;
        config.TAAEnabled = false; // Deterministic frame-to-frame diffs.
        EngineRenderer.SetStage7Config(config);

        UploadFence = Device->CreateFence();
        EnvironmentMap::SkyParams skyParams{};
        skyParams.SunDirection = { 0.5000f, 0.6634f, -0.5567f };
        const std::vector<uint16_t> skyPixels =
            EnvironmentMap::CreateProceduralSky(128, skyParams);
        if (!UploadFence || !Sky.Initialize(*Device, *Context.GetQueue(), *UploadFence,
                128, skyPixels.data(), skyPixels.size(), "Stage8ManorSky") ||
            !EngineRenderer.SetEnvironmentMap(&Sky))
        {
            return false;
        }
        Assets.SetRootDirectory(root / "Content");
        Audio.SetContentRoot(root / "Content");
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
        if (!Audio.Initialize())
        {
            return false;
        }
        if (!Physics.Initialize())
        {
            return false;
        }
        Probe = std::make_unique<RenderProbe>(
            *Device, *Context.GetQueue(), 256, 256, kClearColor);
        if (!Probe || !Probe->IsValid())
        {
            return false;
        }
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
        if (!SceneView.SyncWorld(GameWorld) ||
            !Animations.SyncWorld(GameWorld) ||
            !Physics.SyncWorld(GameWorld))
        {
            return false;
        }
        Audio.SyncWorld(GameWorld, ViewCamera.Position, ViewCamera.GetForwardVector());
        SceneView.BuildFrame(GameWorld, Frame);
        if (Frame.HasActiveCamera)
        {
            ViewCamera.Position = Frame.CameraPosition;
            ViewCamera.LookAt(Frame.CameraPosition + Frame.CameraForward);
            Audio.SyncWorld(GameWorld, ViewCamera.Position, ViewCamera.GetForwardVector());
        }
        return !Frame.Items.empty();
    }

    void TickSystems(float deltaTime)
    {
        Physics.Step(deltaTime, GameWorld);
        Animations.Tick(deltaTime, GameWorld);
        Audio.SyncWorld(GameWorld, ViewCamera.Position, ViewCamera.GetForwardVector());
        SceneView.BuildFrame(GameWorld, Frame);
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
        Audio.Shutdown();
        Animations.Shutdown();
        Physics.Shutdown();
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

EntityId FindEntityByName(World& world, const std::string& name)
{
    for (const auto& entity : world.GetEntities())
    {
        if (entity.GetName() == name)
        {
            return entity.GetId();
        }
    }
    return EntityId::Invalid();
}

TEST(Stage8ManorFullSceneTest, ManorRendersWithAnimationPhysicsAndSpatialAudio)
{
    Stage8ManorHarness harness;
    ASSERT_TRUE(harness.Initialize());
    ASSERT_TRUE(harness.LoadSceneFile());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    EXPECT_EQ(harness.GameWorld.GetEntityCount(), 45u);
    EXPECT_EQ(harness.SceneView.GetUploadedMeshCount(), 11u);
    EXPECT_EQ(harness.SceneView.GetUploadedMaterialCount(), 11u);
    EXPECT_EQ(harness.Frame.Items.size(), 14u);
    EXPECT_GE(harness.Physics.GetBodyCount(), 6u);
    EXPECT_GE(harness.Audio.GetSourceCount(), 4u);
    EXPECT_EQ(harness.GameWorld.GetComponentCount<AudioListenerComponent>(), 1u);
    EXPECT_GE(harness.GameWorld.GetComponentCount<AnimationComponent>(), 1u);
    EXPECT_GE(harness.Animations.GetControllerCount(), 1u);
    EXPECT_GE(harness.Animations.GetSkinnedMeshCount(), 1u);

    // A courtyard rigid body falls under gravity and settles on the ground.
    const EntityId barrel = FindEntityByName(harness.GameWorld, "CourtyardBarrel_1");
    ASSERT_TRUE(barrel.IsValid());
    const auto* initialTransform = harness.GameWorld.GetComponent<TransformComponent>(barrel);
    ASSERT_NE(initialTransform, nullptr);
    const float initialY = initialTransform->Position.Y;
    float finalY = initialY;
    for (uint32_t frame = 0; frame < 90; ++frame)
    {
        harness.TickSystems(1.0f / 60.0f);
        finalY = harness.GameWorld.GetComponent<TransformComponent>(barrel)->Position.Y;
    }
    EXPECT_LT(finalY, initialY - 0.25f);
    EXPECT_GT(finalY, -1.0f);
    EXPECT_FALSE(harness.Physics.PollEvents().empty());

    const PixelImage first = harness.Render();
    for (uint32_t frame = 0; frame < 20; ++frame)
    {
        harness.TickSystems(1.0f / 60.0f);
        harness.Render();
    }
    const PixelImage later = harness.Render();

    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    EXPECT_GT(CountNonClear(later), 10000u);
    uint32_t brightWarm = 0;
    for (uint32_t y = 0; y < later.Height(); ++y)
    {
        for (uint32_t x = 0; x < later.Width(); ++x)
        {
            const Pixel p = later.At(x, y);
            if (p.R > 110 && p.R >= p.B) ++brightWarm;
        }
    }
    EXPECT_GT(brightWarm, 200u);
    EXPECT_GT(CountDifferentPixels(first, later), 50u);

    harness.Shutdown();
}

TEST(Stage8ManorFullSceneTest, DirectionalShadowsPreserveLargeFacadeVisibility)
{
    Stage8ManorHarness harness;
    ASSERT_TRUE(harness.Initialize());
    ASSERT_TRUE(harness.LoadSceneFile());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    CascadeShadowMapConfig config;
    config.CascadeCount = 4;
    config.Resolution = 2048;
    config.MaxDistance = 48.0f;
    config.NormalBiasTexels = 1.5f;
    config.DepthBiasTexels = 2.5f;
    config.ShadowStrength = 0.65f;
    harness.EngineRenderer.SetCascadeShadowConfig(config);
    harness.EngineRenderer.SetCascadeShadowsEnabled(true);

    const PixelImage withShadows = harness.Render();
    harness.EngineRenderer.SetCascadeShadowsEnabled(false);
    const PixelImage withoutShadows = harness.Render();

    // Large architectural facades must not collapse into self-shadowing:
    // their mean luminance should stay close to the unshadowed reference while
    // real occluders (roof overhang, columns, window trim) still cast shadows.
    uint64_t sumOn = 0, sumOff = 0;
    uint32_t darkenedPixels = 0;
    constexpr uint32_t x0 = 64u, x1 = 192u, y0 = 64u, y1 = 192u;
    for (uint32_t y = y0; y < y1; ++y)
    {
        for (uint32_t x = x0; x < x1; ++x)
        {
            const uint32_t on = withShadows.At(x, y).R;
            const uint32_t off = withoutShadows.At(x, y).R;
            sumOn += on;
            sumOff += off;
            if (off > 80 && on + 30 < off) ++darkenedPixels;
        }
    }
    const float meanOn = static_cast<float>(sumOn) / ((x1 - x0) * (y1 - y0));
    const float meanOff = static_cast<float>(sumOff) / ((x1 - x0) * (y1 - y0));
    EXPECT_GT(meanOn / meanOff, 0.75f)
        << "Directional shadows must not black out the manor facade (on=" << meanOn
        << ", off=" << meanOff << ")";
    EXPECT_GT(darkenedPixels, 200u)
        << "Directional shadows should still cast visible occlusion on the manor";
    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);

    harness.Shutdown();
}

} // namespace
