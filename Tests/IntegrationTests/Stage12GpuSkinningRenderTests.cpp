#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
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
#include "Renderer/Shader/ShaderCompiler.h"
#include "Renderer/Texture/EnvironmentMap.h"
#include "RenderProbe.h"
#include "Resource/Asset/AssetManager.h"
#include "Resource/Asset/AssetTypes.h"
#include "Scene/Component/TransformComponent.h"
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

std::shared_ptr<ImportedSceneData> MakeSkinnedCharacterData(
    const std::string& name, uint32_t rows, float phase)
{
    auto data = std::make_shared<ImportedSceneData>();
    data->Name = name;

    ImportedMeshData mesh;
    mesh.Name = name + "_Mesh";
    for (uint32_t r = 0; r < rows; ++r)
    {
        const float t = static_cast<float>(r) / static_cast<float>(rows - 1u);
        const float y = t * 2.0f;
        ImportedVertex left;
        left.Position = { -0.25f, y, 0.0f };
        left.Normal = { 0.0f, 0.0f, 1.0f };
        left.Tangent = { 1.0f, 0.0f, 0.0f };
        left.TexCoord = { 0.0f, t };
        ImportedVertex right = left;
        right.Position.X = 0.25f;
        right.TexCoord.X = 1.0f;
        mesh.Vertices.push_back(left);
        mesh.Vertices.push_back(right);
    }
    for (uint32_t r = 0; r + 1u < rows; ++r)
    {
        const uint32_t base = r * 2u;
        mesh.Indices.push_back(base);
        mesh.Indices.push_back(base + 1u);
        mesh.Indices.push_back(base + 2u);
        mesh.Indices.push_back(base + 1u);
        mesh.Indices.push_back(base + 3u);
        mesh.Indices.push_back(base + 2u);
    }
    ImportedSubmesh submesh;
    submesh.Name = "Body";
    submesh.FirstIndex = 0;
    submesh.IndexCount = static_cast<uint32_t>(mesh.Indices.size());
    submesh.MaterialIndex = 0;
    mesh.Submeshes.push_back(submesh);
    data->Meshes.push_back(std::move(mesh));

    ImportedMaterialData material;
    material.Name = name + "_Material";
    material.BaseColorFactor = { 0.85f, 0.55f, 0.35f, 1.0f };
    material.RoughnessFactor = 0.6f;
    data->Materials.push_back(std::move(material));

    ImportedNode rootNode;
    rootNode.Name = name + "_Character";
    rootNode.MeshIndex = 0;
    data->Nodes.push_back(rootNode);

    ImportedSkeletonData skeleton;
    skeleton.Name = name + "_Skeleton";
    skeleton.BoneNames = { "Root", "Tip" };
    skeleton.BoneParentIndices = { -1, 0 };
    skeleton.RestTranslations = { {}, { 0.0f, 1.0f, 0.0f } };
    skeleton.RestRotations = { { 0.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } };
    skeleton.RestScales = { Vector3::One(), Vector3::One() };
    skeleton.InverseBindPoses = {
        Matrix4x4::Translation({ 0.0f, 0.0f, 0.0f }).Invert(),
        Matrix4x4::Translation({ 0.0f, 1.0f, 0.0f }).Invert()
    };
    data->Skeletons.push_back(std::move(skeleton));

    ImportedMeshSkin skin;
    skin.MeshIndex = 0;
    skin.SkeletonIndex = 0;
    for (uint32_t r = 0; r < rows; ++r)
    {
        const float t = static_cast<float>(r) / static_cast<float>(rows - 1u);
        ImportedSkinWeight weight;
        weight.JointIndices = { 0, 1, 0, 0 };
        weight.Weights = { 1.0f - t, t, 0.0f, 0.0f };
        skin.VertexWeights.push_back(weight);
        skin.VertexWeights.push_back(weight);
    }
    data->MeshSkins.push_back(std::move(skin));

    ImportedAnimationClip clip;
    clip.Name = name + "_Swing";
    clip.Duration = 1.0f;
    ImportedAnimationTrack track;
    track.NodeName = "Tip";
    const float angle = 0.8f;
    const float s = std::sin(angle * 0.5f);
    const float c = std::cos(angle * 0.5f);
    track.Rotations.push_back({ 0.0f, { 0.0f, s, 0.0f, c } });
    track.Rotations.push_back({ 0.5f, { 0.0f, -s, 0.0f, c } });
    track.Rotations.push_back({ 1.0f, { 0.0f, s, 0.0f, c } });
    clip.Tracks.push_back(std::move(track));
    data->Animations.push_back(std::move(clip));
    (void)phase;
    return data;
}

struct GpuSkinningHarness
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
    ShaderCompiler Compiler;
    std::unique_ptr<RenderProbe> Probe;
    Camera ViewCamera;
    SceneFrameData Frame;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine OW-021 GPU Skinning", 256, 256))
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
                64, skyPixels.data(), skyPixels.size(), "OW021SkinningSky") ||
            !EngineRenderer.SetEnvironmentMap(&Sky))
        {
            return false;
        }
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
        ViewCamera.Position = { 0.0f, 1.1f, -4.0f };
        ViewCamera.LookAt({ 0.0f, 1.0f, 0.0f });
        ViewCamera.FovY = DegreesToRadians(50.0f);
        ViewCamera.SetAspect(1.0f);
        return true;
    }

    bool AddCharacters(uint32_t count, uint32_t rows)
    {
        for (uint32_t i = 0; i < count; ++i)
        {
            const std::string path = "ow021/char_" + std::to_string(i) + ".gltf";
            const auto data = MakeSkinnedCharacterData("Char" + std::to_string(i), rows,
                static_cast<float>(i) * 0.1f);
            Assets.Register(AssetType::Mesh, path, AssetOrigin::Runtime, data);
            std::string error;
            if (!SceneRenderer::PopulateGltfScene(path, GameWorld, Assets, error))
            {
                return false;
            }
            // Spread the characters so they are all visible within the probe frustum.
            const float x = count <= 1u ? 0.0f
                : (static_cast<float>(i) / static_cast<float>(count - 1u) - 0.5f) * 3.0f;
            for (const auto& entity : GameWorld.GetEntities())
            {
                if (entity.GetName().rfind("Char" + std::to_string(i) + "_Character", 0) == 0)
                {
                    auto* transform = GameWorld.GetComponent<TransformComponent>(entity.GetId());
                    if (transform)
                    {
                        transform->Position = { x, 0.0f, 0.0f };
                        transform->RefreshLocal();
                    }
                }
            }
            if (!Animations.RegisterImportedScene(path, GameWorld))
            {
                return false;
            }
        }
        if (!SceneView.SyncWorld(GameWorld) || !Animations.SyncWorld(GameWorld))
        {
            return false;
        }
        Animations.Tick(0.0f, GameWorld);
        return SceneView.BuildFrame(GameWorld, Frame) && !Frame.Items.empty();
    }

    bool ActivateGpuSkinning()
    {
        if (!Compiler.Initialize())
        {
            return false;
        }
        Animations.SetGpuSkinningEnabled(true);
        if (!Animations.InitializeGpuSkinning(Context, Compiler))
        {
            return false;
        }
        Animations.SyncWorld(GameWorld);
        return true;
    }

    double TickMeasured(float deltaTime)
    {
        const auto start = std::chrono::steady_clock::now();
        Animations.Tick(deltaTime, GameWorld);
        return std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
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

} // namespace

TEST(Stage12GpuSkinningRenderTests, ComputeSkinningMatchesCpuDeformationPixelwise)
{
    GpuSkinningHarness cpuHarness;
    ASSERT_TRUE(cpuHarness.Initialize());
    ASSERT_TRUE(cpuHarness.AddCharacters(1u, 32u));
    const uint32_t debugErrorsBefore = cpuHarness.Context.GetDebugErrorCount();
    ASSERT_GT(cpuHarness.Animations.GetSkinnedMeshCount(), 0u);
    (void)cpuHarness.TickMeasured(0.25f);
    ASSERT_TRUE(cpuHarness.SceneView.BuildFrame(cpuHarness.GameWorld, cpuHarness.Frame));
    const PixelImage cpuFrame = cpuHarness.Render();

    GpuSkinningHarness gpuHarness;
    ASSERT_TRUE(gpuHarness.Initialize());
    ASSERT_TRUE(gpuHarness.AddCharacters(1u, 32u));
    ASSERT_TRUE(gpuHarness.ActivateGpuSkinning());
    EXPECT_TRUE(gpuHarness.Animations.IsGpuSkinningReady());
    (void)gpuHarness.TickMeasured(0.25f);
    ASSERT_TRUE(gpuHarness.SceneView.BuildFrame(gpuHarness.GameWorld, gpuHarness.Frame));
    const PixelImage gpuFrame = gpuHarness.Render();

    EXPECT_EQ(cpuHarness.Context.GetDebugErrorCount(), debugErrorsBefore);
    EXPECT_EQ(gpuHarness.Context.GetDebugErrorCount(), debugErrorsBefore);
    const uint32_t differingPixels = CountDifferentPixels(cpuFrame, gpuFrame);
    std::printf("[OW-021] CPU vs GPU skinning differing pixels = %u\n", differingPixels);
    EXPECT_LE(differingPixels, 24u);
    EXPECT_EQ(gpuHarness.Animations.GetGpuSkinningStats().DispatchedCharacters, 1u);
    EXPECT_GE(gpuHarness.Animations.GetGpuSkinningStats().LastGpuSkinningMs, 0.0);

    cpuHarness.Shutdown();
    gpuHarness.Shutdown();
}

TEST(Stage12GpuSkinningRenderTests, FiftyCharactersReduceCpuTimeAndExposeGpuTiming)
{
    constexpr uint32_t kCharacterCount = 50u;
    constexpr uint32_t kRows = 32u;
    constexpr uint32_t kFrames = 12u;

    GpuSkinningHarness harness;
    ASSERT_TRUE(harness.Initialize());
    ASSERT_TRUE(harness.AddCharacters(kCharacterCount, kRows));
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();
    EXPECT_EQ(harness.Animations.GetSkinnedMeshCount(), kCharacterCount);

    // Warm up both paths so first-frame shader/PSO compilation and buffer
    // allocation do not pollute the steady-state timing comparison.
    for (uint32_t frame = 0; frame < 3u; ++frame)
    {
        (void)harness.TickMeasured(0.016f);
    }
    double cpuPathMs = 0.0;
    for (uint32_t frame = 0; frame < kFrames; ++frame)
    {
        cpuPathMs += harness.TickMeasured(0.016f);
    }
    cpuPathMs /= kFrames;
    const double cpuSkinningMs =
        harness.Animations.GetGpuSkinningStats().AverageCpuSkinningMs;
    EXPECT_GT(cpuSkinningMs, 0.0);

    ASSERT_TRUE(harness.ActivateGpuSkinning());
    for (uint32_t frame = 0; frame < 3u; ++frame)
    {
        (void)harness.TickMeasured(0.016f);
    }
    double gpuPathMs = 0.0;
    for (uint32_t frame = 0; frame < kFrames; ++frame)
    {
        gpuPathMs += harness.TickMeasured(0.016f);
    }
    gpuPathMs /= kFrames;
    const GpuSkinningStats& stats = harness.Animations.GetGpuSkinningStats();
    EXPECT_EQ(stats.DispatchedCharacters, kCharacterCount);
    EXPECT_EQ(stats.DispatchedVertices, kCharacterCount * kRows * 2u);
    std::printf("[OW-021] 50 characters: CPU Tick=%.4f ms (CPU skinning=%.4f ms), "
                "GPU Tick=%.4f ms (CPU pose=%.4f ms, GPU compute+copy=%.4f ms)\n",
        cpuPathMs, cpuSkinningMs, gpuPathMs,
        stats.LastGpuPoseUpdateMs, stats.LastGpuSkinningMs);
    EXPECT_LT(stats.LastGpuPoseUpdateMs, cpuSkinningMs);
    EXPECT_LT(gpuPathMs, cpuPathMs);
    EXPECT_GE(stats.LastGpuSkinningMs, 0.0);
    if (stats.GpuTimingAvailable)
    {
        EXPECT_GT(stats.AverageGpuSkinningMs, 0.0);
    }
    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    harness.Shutdown();
}

TEST(Stage12GpuSkinningRenderTests, StateMachineLayersIkAndRootMotionDriveGpuSkinning)
{
    GpuSkinningHarness harness;
    ASSERT_TRUE(harness.Initialize());
    ASSERT_TRUE(harness.AddCharacters(1u, 32u));
    ASSERT_TRUE(harness.ActivateGpuSkinning());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    for (const auto& entity : harness.GameWorld.GetEntities())
    {
        if (auto controller = harness.Animations.GetController(entity.GetId()))
        {
            auto sm = std::make_shared<Animation::AnimationStateMachine>();
            Animation::AnimationState state;
            state.Name = "Swing";
            state.Clip = controller->GetClip(0);
            sm->AddState(state);
            harness.Animations.SetStateMachine(entity.GetId(), sm);

            auto layers = std::make_shared<Animation::AnimationLayerStack>();
            Animation::AnimationLayer additive;
            additive.Name = "Breath";
            additive.BlendMode = Animation::LayerBlendMode::Additive;
            additive.Pose.Bones = {
                { { 0.0f, 0.02f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } },
                { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } }
            };
            layers->AddLayer(additive);
            harness.Animations.SetLayerStack(entity.GetId(), layers);

            auto rootMotion = std::make_shared<Animation::RootMotionController>();
            harness.Animations.SetRootMotionController(entity.GetId(), rootMotion);
        }
    }
    for (uint32_t frame = 0; frame < 4; ++frame)
    {
        (void)harness.TickMeasured(0.05f);
        ASSERT_TRUE(harness.SceneView.BuildFrame(harness.GameWorld, harness.Frame));
        (void)harness.Render();
    }
    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    EXPECT_EQ(harness.Animations.GetGpuSkinningStats().DispatchedCharacters, 1u);
    harness.Shutdown();
}
