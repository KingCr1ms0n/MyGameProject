#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "Core/Logging/Log.h"
#include "Core/Math/Matrix4x4.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Shadow/ShadowMap.h"
#include "RenderProbe.h"

namespace
{

using namespace Aether;
using namespace Aether::Math;
using namespace Aether::RHI;
using namespace Aether::Renderer;
using namespace Aether::Test;

struct ShadowHarness
{
    Win32Window Window;
    std::unique_ptr<RHIDevice> Device;
    RHIContext Context;
    Aether::Renderer::Renderer Stage5Renderer;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Shadow Mapping Test", 1280, 720))
        {
            return false;
        }
        Window.Show();
        Device = RHICreateDevice(RHIBackend::D3D12);
        if (!Device || !Context.Initialize(*Device, Window.GetHandle(), 1280, 720))
        {
            return false;
        }
        return Stage5Renderer.Initialize(*Device, Context, AETHER_BASIC_SHADER_PATH);
    }

    void Shutdown()
    {
        Stage5Renderer.Shutdown();
        Context.Shutdown();
        Device.reset();
        Window.Shutdown();
    }
};

// Top-down camera so screen X maps to world +X and screen Y (down) maps to -Z.
Camera MakeTopDownCamera()
{
    Camera camera;
    camera.Position = { 0.0f, 8.0f, -0.01f };
    camera.LookAt(Vector3::Zero());
    camera.FovY = kPi / 4.0f;
    camera.SetAspect(1.0f);
    return camera;
}

constexpr Vector4 kLightA{ -0.50f, -0.80f, 0.30f, 0.0f };
constexpr Vector4 kLightB{  0.50f, -0.80f, 0.30f, 0.0f };
constexpr Vector4 kGrazingLight{ -0.88f, -0.35f, 0.32f, 0.0f };

struct ShadowScene
{
    PBRMaterial FloorMaterial;
    PBRMaterial CasterMaterial;
    std::vector<RenderItem> Items;

    bool Initialize(ShadowHarness& harness)
    {
        PBRMaterialDesc desc{};
        desc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
        desc.DepthStencilFormat = RHIFormat::D32_FLOAT;

        PBRMaterialParams floorParams;
        floorParams.BaseColor = { 0.75f, 0.75f, 0.75f, 1.0f };
        floorParams.Roughness = 0.85f;
        if (!FloorMaterial.Initialize(
                *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
                AETHER_PBR_SHADER_PATH, desc, floorParams))
        {
            return false;
        }

        PBRMaterialParams casterParams;
        casterParams.BaseColor = { 0.65f, 0.35f, 0.20f, 1.0f };
        casterParams.Roughness = 0.55f;
        if (!CasterMaterial.Initialize(
                *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
                AETHER_PBR_SHADER_PATH, desc, casterParams))
        {
            return false;
        }

        RenderItem floor;
        floor.Mesh = &harness.Stage5Renderer.GetPlaneMesh();
        floor.PBR = &FloorMaterial;
        // Plane faces -Z in local space; rotate +90 deg about X so it faces +Y.
        floor.Model = Matrix4x4::Scaling(6.0f, 6.0f, 1.0f) *
                      Matrix4x4::RotationX(kPi * 0.5f);
        floor.NormalMatrix = floor.Model.NormalMatrix();

        RenderItem caster;
        caster.Mesh = &harness.Stage5Renderer.GetSphereMesh();
        caster.PBR = &CasterMaterial;
        caster.Model = Matrix4x4::Scaling(0.7f, 0.7f, 0.7f) *
                       Matrix4x4::Translation(0.0f, 1.2f, 0.0f);
        caster.NormalMatrix = caster.Model.NormalMatrix();

        Items = { floor, caster };
        return true;
    }

    void Shutdown()
    {
        CasterMaterial.Shutdown();
        FloorMaterial.Shutdown();
    }
};

PixelImage RenderScene(
    ShadowHarness& harness, ShadowScene& scene, RenderProbe& probe,
    const Vector4& lightDirection)
{
    constexpr float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    const Vector4 lightColor{ 1.0f, 1.0f, 1.0f, 0.0f };
    const Vector4 ambientLight{ 0.02f, 0.02f, 0.02f, 0.0f };
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), MakeTopDownCamera(), scene.Items, clearColor,
        lightDirection, lightColor, ambientLight);
    return probe.ReadPixels(harness.Context.GetFrameCount());
}

struct ShadowStats
{
    uint32_t DarkenedPixels = 0;
    double CentroidX = 0.0;
    double CentroidY = 0.0;
    int32_t MaxDarkening = 0;
};

// Compares two renders of the same scene to isolate the shadow contribution.
ShadowStats MeasureShadowDifference(const PixelImage& baseline, const PixelImage& shadowed)
{
    ShadowStats stats;
    double sumX = 0.0;
    double sumY = 0.0;
    for (uint32_t y = 0; y < baseline.Height(); ++y)
    {
        for (uint32_t x = 0; x < baseline.Width(); ++x)
        {
            const int32_t delta = static_cast<int32_t>(baseline.At(x, y).R) -
                                  static_cast<int32_t>(shadowed.At(x, y).R);
            stats.MaxDarkening = std::max(stats.MaxDarkening, delta);
            if (delta > 20)
            {
                ++stats.DarkenedPixels;
                sumX += x;
                sumY += y;
            }
        }
    }
    if (stats.DarkenedPixels > 0)
    {
        stats.CentroidX = sumX / stats.DarkenedPixels;
        stats.CentroidY = sumY / stats.DarkenedPixels;
    }
    return stats;
}

uint32_t CountDarkenedInBox(
    const PixelImage& baseline, const PixelImage& shadowed,
    uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1, int32_t threshold)
{
    uint32_t count = 0;
    for (uint32_t y = y0; y < y1; ++y)
    {
        for (uint32_t x = x0; x < x1; ++x)
        {
            const int32_t delta = static_cast<int32_t>(baseline.At(x, y).R) -
                                  static_cast<int32_t>(shadowed.At(x, y).R);
            if (delta > threshold)
            {
                ++count;
            }
        }
    }
    return count;
}

uint32_t CountPenumbraPixels(
    const PixelImage& baseline, const PixelImage& shadowed)
{
    uint32_t count = 0;
    for (uint32_t y = 0; y < baseline.Height(); ++y)
    {
        for (uint32_t x = 0; x < baseline.Width(); ++x)
        {
            const int32_t delta = static_cast<int32_t>(baseline.At(x, y).R) -
                                  static_cast<int32_t>(shadowed.At(x, y).R);
            if (delta > 10 && delta < 90)
            {
                ++count;
            }
        }
    }
    return count;
}

TEST(ShadowMapping, DirectionalShadowCastsOntoFloorAndFollowsLightDirection)
{
    ShadowHarness harness;
    ASSERT_TRUE(harness.Initialize());
    ASSERT_TRUE(harness.Stage5Renderer.GetShadowMap().IsInitialized());
    EXPECT_FALSE(harness.Stage5Renderer.IsShadowsEnabled());

    ShadowScene scene;
    ASSERT_TRUE(scene.Initialize(harness));

    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), 128, 128);
    ASSERT_TRUE(probe.IsValid());

    harness.Stage5Renderer.SetShadowsEnabled(false);
    const PixelImage baseline = RenderScene(harness, scene, probe, kLightA);

    harness.Stage5Renderer.SetShadowsEnabled(true);
    const PixelImage shadowA = RenderScene(harness, scene, probe, kLightA);
    const ShadowStats statsA = MeasureShadowDifference(baseline, shadowA);

    EXPECT_GT(statsA.DarkenedPixels, 120u)
        << "Directional shadow must darken a visible region of the floor";
    EXPECT_LT(statsA.DarkenedPixels, 3500u)
        << "Shadow should not darken the entire frame (self-shadow acne)";
    EXPECT_GT(statsA.MaxDarkening, 35)
        << "Shadowed floor must be substantially darker than lit floor";
    EXPECT_LT(statsA.CentroidX, 64.0)
        << "Light traveling toward -X should cast the shadow to the left";
    EXPECT_LT(statsA.CentroidY, 64.0)
        << "Light traveling toward +Z should cast the shadow upward on screen";

    EXPECT_LE(std::abs(static_cast<int>(baseline.At(112, 112).R) -
                       static_cast<int>(shadowA.At(112, 112).R)), 3)
        << "Unoccluded floor must remain lit";

    const PixelImage shadowB = RenderScene(harness, scene, probe, kLightB);
    const ShadowStats statsB = MeasureShadowDifference(baseline, shadowB);
    EXPECT_GT(statsB.DarkenedPixels, 120u);
    EXPECT_GT(statsB.CentroidX, statsA.CentroidX + 15.0)
        << "Shadow centroid must follow the directional light direction";

    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    harness.Stage5Renderer.SetShadowsEnabled(false);
    scene.Shutdown();
    harness.Shutdown();
}

TEST(ShadowMapping, NormalAndDepthBiasSuppressSelfShadowAcneAndPCFWidensPenumbra)
{
    ShadowHarness harness;
    ASSERT_TRUE(harness.Initialize());
    ShadowScene scene;
    ASSERT_TRUE(scene.Initialize(harness));

    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), 128, 128);
    ASSERT_TRUE(probe.IsValid());

    const ShadowMapConfig biased = harness.Stage5Renderer.GetShadowMap().GetConfig();
    harness.Stage5Renderer.SetShadowsEnabled(false);
    const PixelImage baseline = RenderScene(harness, scene, probe, kGrazingLight);

    harness.Stage5Renderer.SetShadowsEnabled(true);
    harness.Stage5Renderer.SetShadowConfig(biased);
    const PixelImage withBias = RenderScene(harness, scene, probe, kGrazingLight);

    ShadowMapConfig unbiased = biased;
    unbiased.DepthBias = 0;
    unbiased.SlopeScaledDepthBias = 0.0f;
    unbiased.DepthBiasNormalized = 0.0f;
    unbiased.NormalBias = 0.0f;
    harness.Stage5Renderer.SetShadowConfig(unbiased);
    const PixelImage withoutBias = RenderScene(harness, scene, probe, kGrazingLight);

    // Count darkened pixels inside the sphere's screen-space box; self-shadow
    // acne appears there without bias and is suppressed with bias.
    const uint32_t acneWithBias =
        CountDarkenedInBox(baseline, withBias, 50, 50, 78, 78, 25);
    const uint32_t acneWithoutBias =
        CountDarkenedInBox(baseline, withoutBias, 50, 50, 78, 78, 25);
    EXPECT_GT(acneWithoutBias, acneWithBias)
        << "Depth/normal bias should reduce self-shadowing on the lit sphere";
    EXPECT_EQ(acneWithBias, 0u)
        << "A biased sphere should not exhibit self-shadow acne";

    // Wider PCF radius increases the number of soft transition pixels.
    ShadowMapConfig soft = biased;
    soft.PCFRadius = 3.0f;
    harness.Stage5Renderer.SetShadowConfig(soft);
    const PixelImage softShadow = RenderScene(harness, scene, probe, kLightA);

    ShadowMapConfig tight = biased;
    tight.PCFRadius = 0.05f;
    harness.Stage5Renderer.SetShadowConfig(tight);
    const PixelImage tightShadow = RenderScene(harness, scene, probe, kLightA);

    const PixelImage baselineA = [&]()
    {
        harness.Stage5Renderer.SetShadowsEnabled(false);
        return RenderScene(harness, scene, probe, kLightA);
    }();

    EXPECT_GT(CountPenumbraPixels(baselineA, softShadow),
              CountPenumbraPixels(baselineA, tightShadow))
        << "Larger PCF radius should widen the shadow penumbra";

    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    harness.Stage5Renderer.SetShadowsEnabled(false);
    harness.Stage5Renderer.SetShadowConfig(biased);
    scene.Shutdown();
    harness.Shutdown();
}

TEST(ShadowMapping, ShadowDepthReadbackAndOnScreenFramesResizeStayClean)
{
    ShadowHarness harness;
    ASSERT_TRUE(harness.Initialize());
    ShadowScene scene;
    ASSERT_TRUE(scene.Initialize(harness));

    harness.Stage5Renderer.SetShadowsEnabled(true);
    Camera camera = MakeTopDownCamera();
    camera.SetAspect(16.0f / 9.0f);
    constexpr float clearColor[4] = { 0.02f, 0.03f, 0.05f, 1.0f };
    harness.Stage5Renderer.RenderFrame(
        camera, scene.Items, clearColor, kLightA,
        { 1.0f, 1.0f, 1.0f, 0.0f }, { 0.02f, 0.02f, 0.02f, 0.0f });

    // Read back the D32_FLOAT shadow map to verify caster depth was written.
    auto& shadowTexture = harness.Stage5Renderer.GetShadowMap().GetTexture();
    const uint32_t size = shadowTexture.GetWidth();
    const uint32_t rowPitch = (size * 4u + 255u) & ~255u;
    RHIBufferDesc readbackDesc{};
    readbackDesc.SizeInBytes = static_cast<uint64_t>(rowPitch) * size;
    readbackDesc.Usage = RHIBufferUsage::CopyDest | RHIBufferUsage::Readback;
    readbackDesc.CPUAccessible = true;
    auto readback = harness.Device->CreateBuffer(readbackDesc);
    auto fence = harness.Device->CreateFence();
    ASSERT_NE(readback, nullptr);
    ASSERT_NE(fence, nullptr);

    auto copyList = harness.Device->CreateCommandList(RHICommandQueueType::Direct);
    ASSERT_NE(copyList, nullptr);
    ASSERT_TRUE(copyList->Reset());
    copyList->TransitionBarrier(
        shadowTexture, RHIResourceState::ShaderResource, RHIResourceState::CopySource);
    copyList->CopyTextureToBuffer(shadowTexture, *readback, 0, 0, size, size);
    copyList->TransitionBarrier(
        shadowTexture, RHIResourceState::CopySource, RHIResourceState::ShaderResource);
    ASSERT_TRUE(copyList->Close());

    const uint64_t fenceValue = fence->GetCompletedValue() + 1;
    harness.Context.GetQueue()->Execute(*copyList);
    harness.Context.GetQueue()->Signal(*fence, fenceValue);
    ASSERT_TRUE(fence->Wait(fenceValue));

    const auto* bytes = static_cast<const uint8_t*>(readback->Map());
    ASSERT_NE(bytes, nullptr);
    uint32_t clearedTexels = 0;
    uint32_t casterTexels = 0;
    for (uint32_t y = 0; y < size; ++y)
    {
        for (uint32_t x = 0; x < size; ++x)
        {
            float depth = 1.0f;
            std::memcpy(&depth, bytes + static_cast<std::size_t>(y) * rowPitch + x * 4u, 4);
            if (depth >= 0.9999f)
            {
                ++clearedTexels;
            }
            else if (depth > 0.0f && depth < 0.9999f)
            {
                ++casterTexels;
            }
        }
    }
    readback->Unmap();
    EXPECT_GT(clearedTexels, 0u);
    EXPECT_GT(casterTexels, 0u)
        << "Shadow caster must write depth values into the shadow map";

    for (int i = 0; i < 3; ++i)
    {
        harness.Stage5Renderer.RenderFrame(
            camera, scene.Items, clearColor, kLightA,
            { 1.0f, 1.0f, 1.0f, 0.0f }, { 0.02f, 0.02f, 0.02f, 0.0f });
    }
    ASSERT_TRUE(harness.Context.Resize(960, 540));
    camera.SetAspect(960.0f / 540.0f);
    for (int i = 0; i < 3; ++i)
    {
        harness.Stage5Renderer.RenderFrame(
            camera, scene.Items, clearColor, kLightA,
            { 1.0f, 1.0f, 1.0f, 0.0f }, { 0.02f, 0.02f, 0.02f, 0.0f });
    }
    harness.Context.WaitForGPU();
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    harness.Stage5Renderer.SetShadowsEnabled(false);
    scene.Shutdown();
    harness.Shutdown();
}

} // namespace
