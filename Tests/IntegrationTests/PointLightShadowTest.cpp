#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "Core/Logging/Log.h"
#include "Core/Math/Matrix4x4.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Lighting/Light.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Shadow/PointLightShadowMap.h"
#include "RenderProbe.h"

namespace
{

using namespace Aether;
using namespace Aether::Math;
using namespace Aether::RHI;
using namespace Aether::Renderer;
using namespace Aether::Test;

constexpr float kPi = 3.14159265358979323846f;

struct PointShadowHarness
{
    Win32Window Window;
    std::unique_ptr<RHIDevice> Device;
    RHIContext Context;
    Aether::Renderer::Renderer Stage5Renderer;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Point Light Shadow Test", 1280, 720))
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

void ExpectVectorNear(const Vector3& actual, const Vector3& expected, float tol = 1e-5f)
{
    EXPECT_NEAR(actual.X, expected.X, tol);
    EXPECT_NEAR(actual.Y, expected.Y, tol);
    EXPECT_NEAR(actual.Z, expected.Z, tol);
}

Camera MakePointShadowCamera()
{
    Camera camera;
    camera.Position = { 0.0f, 3.0f, -7.0f };
    camera.LookAt({ 0.0f, 0.5f, 0.0f });
    camera.FovY = kPi / 4.0f;
    camera.NearZ = 0.1f;
    camera.FarZ = 100.0f;
    camera.SetAspect(1.0f);
    return camera;
}

struct PointShadowScene
{
    PBRMaterial FloorMaterial;
    PBRMaterial CasterMaterial;
    std::vector<RenderItem> Items;

    bool Initialize(PointShadowHarness& harness)
    {
        PBRMaterialDesc desc{};
        desc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
        desc.DepthStencilFormat = RHIFormat::D32_FLOAT;

        PBRMaterialParams floorParams;
        floorParams.BaseColor = { 0.80f, 0.80f, 0.80f, 1.0f };
        floorParams.Roughness = 0.90f;
        if (!FloorMaterial.Initialize(
                *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
                AETHER_PBR_SHADER_PATH, desc, floorParams))
        {
            return false;
        }

        PBRMaterialParams casterParams;
        casterParams.BaseColor = { 0.70f, 0.35f, 0.20f, 1.0f };
        casterParams.Roughness = 0.65f;
        if (!CasterMaterial.Initialize(
                *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
                AETHER_PBR_SHADER_PATH, desc, casterParams))
        {
            return false;
        }

        RenderItem floor;
        floor.Mesh = &harness.Stage5Renderer.GetPlaneMesh();
        floor.PBR = &FloorMaterial;
        floor.Model = Matrix4x4::Scaling(20.0f, 20.0f, 1.0f) *
                      Matrix4x4::RotationX(kPi * 0.5f);
        floor.NormalMatrix = floor.Model.NormalMatrix();
        Items.push_back(floor);

        RenderItem caster;
        caster.Mesh = &harness.Stage5Renderer.GetSphereMesh();
        caster.PBR = &CasterMaterial;
        caster.Model = Matrix4x4::Scaling(0.6f, 0.6f, 0.6f) *
                       Matrix4x4::Translation(0.0f, 1.6f, 0.0f);
        caster.NormalMatrix = caster.Model.NormalMatrix();
        Items.push_back(caster);
        return true;
    }

    void Shutdown()
    {
        CasterMaterial.Shutdown();
        FloorMaterial.Shutdown();
    }
};

PixelImage RenderPointShadowScene(
    PointShadowHarness& harness, PointShadowScene& scene, RenderProbe& probe,
    const Camera& camera, const std::vector<Light>& localLights)
{
    constexpr float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    // Suppress the directional light so only the shadow-casting point lights
    // contribute to the receiver, keeping A/B pixel comparisons unambiguous.
    const Vector4 noDirectional{ 0.0f, -1.0f, 0.0f, 0.0f };
    const Vector4 lightColor = Vector4::Zero();
    const Vector4 ambientLight{ 0.02f, 0.02f, 0.02f, 0.0f };
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, scene.Items, clearColor,
        noDirectional, lightColor, ambientLight, localLights);
    return probe.ReadPixels(harness.Context.GetFrameCount());
}

TEST(PointLightShadow, CubeFaceBasesAndProjectionsMatchDirectXConvention)
{
    const auto bases = PointLightShadowMap::GetFaceBases();
    ASSERT_EQ(bases.size(), kCubeFaceCount);

    const Vector3 expectedDirections[kCubeFaceCount] = {
        Vector3::UnitX(), -Vector3::UnitX(),
        Vector3::UnitY(), -Vector3::UnitY(),
        Vector3::UnitZ(), -Vector3::UnitZ()
    };
    for (uint32_t face = 0; face < kCubeFaceCount; ++face)
    {
        ExpectVectorNear(bases[face].Direction, expectedDirections[face]);
        EXPECT_NEAR(bases[face].Right.Length(), 1.0f, 1e-5f);
        EXPECT_NEAR(bases[face].Up.Length(), 1.0f, 1e-5f);
        EXPECT_NEAR(bases[face].Right.Dot(bases[face].Up), 0.0f, 1e-5f);
        EXPECT_NEAR(bases[face].Right.Dot(bases[face].Direction), 0.0f, 1e-5f);
        // LookAtLH computes right = up.Cross(forward), up = forward.Cross(right).
        ExpectVectorNear(
            bases[face].Up.Cross(bases[face].Direction).Normalize(), bases[face].Right);
        ExpectVectorNear(
            bases[face].Direction.Cross(bases[face].Right).Normalize(), bases[face].Up);
        EXPECT_EQ(PointLightShadowMap::ComputeCubeFace(bases[face].Direction), face);
    }

    EXPECT_EQ(PointLightShadowMap::ComputeCubeFace({ 1.0f, 0.4f, -0.2f }), 0u);
    EXPECT_EQ(PointLightShadowMap::ComputeCubeFace({ -1.0f, -0.4f, 0.2f }), 1u);
    EXPECT_EQ(PointLightShadowMap::ComputeCubeFace({ 0.2f, 1.0f, 0.4f }), 2u);
    EXPECT_EQ(PointLightShadowMap::ComputeCubeFace({ -0.2f, -1.0f, -0.4f }), 3u);
    EXPECT_EQ(PointLightShadowMap::ComputeCubeFace({ 0.4f, -0.2f, 1.0f }), 4u);
    EXPECT_EQ(PointLightShadowMap::ComputeCubeFace({ -0.4f, 0.2f, -1.0f }), 5u);

    const Vector3 lightPos{ 1.5f, 3.0f, -2.0f };
    const auto projections = PointLightShadowMap::BuildFaceViewProjections(
        lightPos, 0.1f, 12.0f);
    for (uint32_t face = 0; face < kCubeFaceCount; ++face)
    {
        const Vector3 dir = bases[face].Direction;
        const Vector4 center = Vector4(lightPos + dir * 4.0f, 1.0f) *
                               projections[face];
        const Vector3 ndc = center.XYZ() / center.W;
        EXPECT_NEAR(ndc.X, 0.0f, 1e-5f);
        EXPECT_NEAR(ndc.Y, 0.0f, 1e-5f);
        EXPECT_GT(ndc.Z, 0.0f);
        EXPECT_LT(ndc.Z, 1.0f);

        const Vector4 nearPoint = Vector4(lightPos + dir * 1.0f, 1.0f) *
                                  projections[face];
        const Vector4 farPoint = Vector4(lightPos + dir * 11.0f, 1.0f) *
                                 projections[face];
        const float nearDepth = nearPoint.Z / nearPoint.W;
        const float farDepth = farPoint.Z / farPoint.W;
        EXPECT_LT(nearDepth, farDepth);
        EXPECT_GT(nearDepth, 0.0f);
        EXPECT_LT(farDepth, 1.0f);
    }
}

TEST(PointLightShadow, BuildPointLightShadowsSelectsFirstPointLightsAndMapsSlots)
{
    std::vector<Light> lights;
    lights.push_back(Light::MakeSpot({ -1.0f, 2.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }));
    lights.push_back(Light::MakePoint({ 0.0f, 3.0f, 0.0f }, Vector3::One(), 20.0f, 9.0f));
    lights.push_back(Light::MakePoint({ 4.0f, 2.0f, 1.0f }, Vector3::One(), 20.0f, 15.0f));
    lights.push_back(Light::MakePoint({ 8.0f, 2.0f, 1.0f }, Vector3::One(), 20.0f, 15.0f));

    PointLightShadowMapConfig config;
    config.NearPlane = 0.2f;
    const auto frame = PointLightShadowMap::BuildPointLightShadows(lights, config);

    ASSERT_EQ(frame.Count, kMaxPointShadowLights);
    EXPECT_EQ(frame.LightIndices[0], 1u);
    EXPECT_EQ(frame.LightIndices[1], 2u);
    EXPECT_FLOAT_EQ(frame.FarPlanes[0], 9.0f);
    EXPECT_FLOAT_EQ(frame.FarPlanes[1], 15.0f);

    // Face matrices must be centered on each light's own position.
    for (uint32_t slot = 0; slot < frame.Count; ++slot)
    {
        const Vector3 lightPos = lights[frame.LightIndices[slot]].Position;
        for (uint32_t face = 0; face < kCubeFaceCount; ++face)
        {
            const Matrix4x4& vp = frame.ViewProjections[slot * kCubeFaceCount + face];
            const Vector4 clip = Vector4(lightPos, 1.0f) * vp;
            EXPECT_NEAR(clip.W, 0.0f, 1e-3f);
        }
    }
}

TEST(PointLightShadow, PointLightCastsOmnidirectionalShadowWithHardwarePCF)
{
    PointShadowHarness harness;
    ASSERT_TRUE(harness.Initialize());
    ASSERT_TRUE(harness.Stage5Renderer.GetPointLightShadowMap().IsInitialized());
    EXPECT_FALSE(harness.Stage5Renderer.IsPointLightShadowsEnabled());

    PointShadowScene scene;
    ASSERT_TRUE(scene.Initialize(harness));
    const Camera camera = MakePointShadowCamera();
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), 128, 128);
    ASSERT_TRUE(probe.IsValid());

    PointLightShadowMapConfig config = harness.Stage5Renderer.GetPointLightShadowMap().GetConfig();
    config.FaceResolution = 256;
    config.PCFRadius = 1.0f;
    harness.Stage5Renderer.SetPointLightShadowConfig(config);

    const std::vector<Light> lights = {
        Light::MakePoint({ 0.0f, 3.2f, 0.0f }, Vector3::One(), 45.0f, 12.0f)
    };
    harness.Stage5Renderer.SetPointLightShadowsEnabled(false);
    const PixelImage baseline =
        RenderPointShadowScene(harness, scene, probe, camera, lights);

    harness.Stage5Renderer.SetPointLightShadowsEnabled(true);
    const PixelImage shadowed =
        RenderPointShadowScene(harness, scene, probe, camera, lights);

    uint32_t darkenedPixels = 0;
    uint32_t distantChanges = 0;
    int32_t maxDarkening = 0;
    double centroidX = 0.0;
    double centroidY = 0.0;
    double totalWeight = 0.0;
    for (uint32_t y = 0; y < baseline.Height(); ++y)
    {
        for (uint32_t x = 0; x < baseline.Width(); ++x)
        {
            const int32_t delta = static_cast<int32_t>(baseline.At(x, y).R) -
                                  static_cast<int32_t>(shadowed.At(x, y).R);
            maxDarkening = std::max(maxDarkening, delta);
            if (delta > 20)
            {
                ++darkenedPixels;
                centroidX += static_cast<double>(x) * delta;
                centroidY += static_cast<double>(y) * delta;
                totalWeight += delta;
                // The light's shadow is confined to the sphere's footprint;
                // far floor corners must remain unaffected.
                const int32_t dx = static_cast<int32_t>(x) - 64;
                const int32_t dy = static_cast<int32_t>(y) - 90;
                if (dx * dx + dy * dy > 55 * 55)
                {
                    ++distantChanges;
                }
            }
        }
    }
    EXPECT_GT(darkenedPixels, 80u)
        << "Point light shadow must darken the floor beneath the occluder";
    EXPECT_GT(maxDarkening, 60)
        << "Shadowed floor must be substantially darker than lit floor";
    EXPECT_EQ(distantChanges, 0u)
        << "Shadow must be localized to the occluded region";
    ASSERT_GT(totalWeight, 0.0);
    EXPECT_NEAR(centroidX / totalWeight, 64.0, 10.0)
        << "Shadow centroid must be horizontally aligned with the occluder";
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    harness.Stage5Renderer.SetPointLightShadowsEnabled(false);
    scene.Shutdown();
    harness.Shutdown();
}

TEST(PointLightShadow, TwoPointLightsShadowIndependently)
{
    PointShadowHarness harness;
    ASSERT_TRUE(harness.Initialize());
    PointShadowScene scene;
    ASSERT_TRUE(scene.Initialize(harness));
    const Camera camera = MakePointShadowCamera();
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), 128, 128);
    ASSERT_TRUE(probe.IsValid());

    PointLightShadowMapConfig config = harness.Stage5Renderer.GetPointLightShadowMap().GetConfig();
    config.FaceResolution = 256;
    harness.Stage5Renderer.SetPointLightShadowConfig(config);
    harness.Stage5Renderer.SetPointLightShadowsEnabled(true);

    const std::vector<Light> oneLight = {
        Light::MakePoint({ 0.0f, 3.2f, 0.0f }, Vector3::One(), 45.0f, 12.0f)
    };
    const std::vector<Light> twoLights = {
        oneLight[0],
        Light::MakePoint({ -3.0f, 3.2f, 0.0f }, Vector3::One(), 45.0f, 12.0f)
    };

    const PixelImage oneShadowed =
        RenderPointShadowScene(harness, scene, probe, camera, oneLight);
    const PixelImage twoShadowed =
        RenderPointShadowScene(harness, scene, probe, camera, twoLights);

    harness.Stage5Renderer.SetPointLightShadowsEnabled(false);
    const PixelImage noShadows =
        RenderPointShadowScene(harness, scene, probe, camera, twoLights);

    uint32_t shadowPixelsOne = 0;
    uint32_t shadowPixelsTwo = 0;
    for (uint32_t y = 0; y < noShadows.Height(); ++y)
    {
        for (uint32_t x = 0; x < noShadows.Width(); ++x)
        {
            if (static_cast<int32_t>(noShadows.At(x, y).R) -
                    static_cast<int32_t>(oneShadowed.At(x, y).R) > 20)
            {
                ++shadowPixelsOne;
            }
            if (static_cast<int32_t>(noShadows.At(x, y).R) -
                    static_cast<int32_t>(twoShadowed.At(x, y).R) > 20)
            {
                ++shadowPixelsTwo;
            }
        }
    }
    EXPECT_GT(shadowPixelsOne, 40u);
    EXPECT_GT(shadowPixelsTwo, 40u);
    // Adding a second unoccluded point light fills in the first light's shadow.
    EXPECT_LT(shadowPixelsTwo, shadowPixelsOne)
        << "The second light should reduce the shadow cast by the first";
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    harness.Stage5Renderer.SetPointLightShadowsEnabled(false);
    scene.Shutdown();
    harness.Shutdown();
}

TEST(PointLightShadow, HorizontalCubeFacesCastShadowsOnBothSides)
{
    PointShadowHarness harness;
    ASSERT_TRUE(harness.Initialize());
    PointShadowScene scene;
    ASSERT_TRUE(scene.Initialize(harness));
    const Camera camera = MakePointShadowCamera();
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), 128, 128);
    ASSERT_TRUE(probe.IsValid());

    PointLightShadowMapConfig config = harness.Stage5Renderer.GetPointLightShadowMap().GetConfig();
    config.FaceResolution = 256;
    harness.Stage5Renderer.SetPointLightShadowConfig(config);

    const std::vector<Light> lights = {
        Light::MakePoint({ 0.0f, 1.6f, 0.0f }, Vector3::One(), 55.0f, 12.0f)
    };
    harness.Stage5Renderer.SetPointLightShadowsEnabled(false);
    const PixelImage baseline =
        RenderPointShadowScene(harness, scene, probe, camera, lights);
    harness.Stage5Renderer.SetPointLightShadowsEnabled(true);

    auto shadowCentroidX = [&baseline](const PixelImage& shadowed, uint32_t& darkened)
    {
        double sum = 0.0;
        double weight = 0.0;
        darkened = 0;
        for (uint32_t y = 0; y < baseline.Height(); ++y)
        {
            for (uint32_t x = 0; x < baseline.Width(); ++x)
            {
                const int32_t delta = static_cast<int32_t>(baseline.At(x, y).R) -
                                      static_cast<int32_t>(shadowed.At(x, y).R);
                if (delta > 20)
                {
                    ++darkened;
                    sum += static_cast<double>(x) * delta;
                    weight += delta;
                }
            }
        }
        return weight > 0.0 ? static_cast<float>(sum / weight) : -1.0f;
    };

    // Occluder to the +X side of the light: only the +X cube face sees it.
    scene.Items[1].Model = Matrix4x4::Scaling(0.5f, 0.5f, 0.5f) *
                           Matrix4x4::Translation(1.0f, 1.6f, 0.0f);
    scene.Items[1].NormalMatrix = scene.Items[1].Model.NormalMatrix();
    uint32_t rightShadowPixels = 0;
    const float rightCentroid =
        shadowCentroidX(RenderPointShadowScene(harness, scene, probe, camera, lights),
                        rightShadowPixels);

    // Mirror to -X: only the -X cube face sees it now.
    scene.Items[1].Model = Matrix4x4::Scaling(0.5f, 0.5f, 0.5f) *
                           Matrix4x4::Translation(-1.0f, 1.6f, 0.0f);
    scene.Items[1].NormalMatrix = scene.Items[1].Model.NormalMatrix();
    uint32_t leftShadowPixels = 0;
    const float leftCentroid =
        shadowCentroidX(RenderPointShadowScene(harness, scene, probe, camera, lights),
                        leftShadowPixels);

    EXPECT_GT(rightShadowPixels, 30u);
    EXPECT_GT(leftShadowPixels, 30u);
    EXPECT_GT(rightCentroid, 70.0f)
        << "+X occluder must cast its shadow to the screen right";
    EXPECT_LT(leftCentroid, 58.0f)
        << "-X occluder must cast its shadow to the screen left";
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    harness.Stage5Renderer.SetPointLightShadowsEnabled(false);
    scene.Shutdown();
    harness.Shutdown();
}

TEST(PointLightShadow, CascadeAndPointLightShadowsCoexist)
{
    PointShadowHarness harness;
    ASSERT_TRUE(harness.Initialize());
    PointShadowScene scene;
    ASSERT_TRUE(scene.Initialize(harness));
    const Camera camera = MakePointShadowCamera();
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), 128, 128);
    ASSERT_TRUE(probe.IsValid());

    CascadeShadowMapConfig cascadeConfig =
        harness.Stage5Renderer.GetCascadeShadowMap().GetConfig();
    cascadeConfig.Resolution = 128;
    cascadeConfig.MaxDistance = 16.0f;
    harness.Stage5Renderer.SetCascadeShadowConfig(cascadeConfig);

    PointLightShadowMapConfig pointConfig =
        harness.Stage5Renderer.GetPointLightShadowMap().GetConfig();
    pointConfig.FaceResolution = 128;
    harness.Stage5Renderer.SetPointLightShadowConfig(pointConfig);

    const std::vector<Light> lights = {
        Light::MakePoint({ 2.0f, 3.2f, 0.0f }, Vector3::One(), 45.0f, 12.0f)
    };
    constexpr float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    const Vector4 lightDirection{ -0.50f, -0.80f, 0.30f, 0.0f };
    const Vector4 lightColor{ 0.60f, 0.60f, 0.60f, 0.0f };
    const Vector4 ambientLight{ 0.02f, 0.02f, 0.02f, 0.0f };

    // Point-only first: both shadow passes must be able to run in one prePass.
    harness.Stage5Renderer.SetCascadeShadowsEnabled(false);
    harness.Stage5Renderer.SetPointLightShadowsEnabled(true);
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, scene.Items, clearColor,
        lightDirection, lightColor, ambientLight, lights);
    const PixelImage pointOnly = probe.ReadPixels(harness.Context.GetFrameCount());

    harness.Stage5Renderer.SetCascadeShadowsEnabled(true);
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, scene.Items, clearColor,
        lightDirection, lightColor, ambientLight, lights);
    const PixelImage combined = probe.ReadPixels(harness.Context.GetFrameCount());

    EXPECT_GT(CountDifferentPixels(pointOnly, combined), 100u)
        << "Directional cascades must still contribute when point shadows are active";
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u)
        << "Both shadow arrays must be in ShaderResource layout for PBR sampling";

    harness.Stage5Renderer.SetCascadeShadowsEnabled(false);
    harness.Stage5Renderer.SetPointLightShadowsEnabled(false);
    scene.Shutdown();
    harness.Shutdown();
}

TEST(PointLightShadow, CubeFaceDepthReadbackAndOnScreenFramesResizeStayClean)
{
    PointShadowHarness harness;
    ASSERT_TRUE(harness.Initialize());
    PointShadowScene scene;
    ASSERT_TRUE(scene.Initialize(harness));

    PointLightShadowMapConfig config = harness.Stage5Renderer.GetPointLightShadowMap().GetConfig();
    config.FaceResolution = 128;
    harness.Stage5Renderer.SetPointLightShadowConfig(config);
    harness.Stage5Renderer.SetPointLightShadowsEnabled(true);

    const std::vector<Light> lights = {
        Light::MakePoint({ 0.0f, 3.2f, 0.0f }, Vector3::One(), 45.0f, 12.0f)
    };
    Camera camera = MakePointShadowCamera();
    camera.SetAspect(16.0f / 9.0f);
    constexpr float clearColor[4] = { 0.02f, 0.03f, 0.05f, 1.0f };
    for (int i = 0; i < 3; ++i)
    {
        harness.Stage5Renderer.RenderFrame(
            camera, scene.Items, clearColor, { 0.0f, -1.0f, 0.0f, 0.0f },
            Vector4::Zero(), { 0.02f, 0.02f, 0.02f, 0.0f }, lights);
    }
    harness.Context.WaitForGPU();

    auto& cubeArray = harness.Stage5Renderer.GetPointLightShadowMap().GetTexture();
    ASSERT_EQ(cubeArray.GetArraySize(), kMaxPointShadowLights * kCubeFaceCount);
    const uint32_t size = cubeArray.GetWidth();
    const uint32_t rowPitch = (size * 4u + 255u) & ~255u;
    RHIBufferDesc readbackDesc{};
    readbackDesc.SizeInBytes = static_cast<uint64_t>(rowPitch) * size;
    readbackDesc.Usage = RHIBufferUsage::CopyDest | RHIBufferUsage::Readback;
    readbackDesc.CPUAccessible = true;
    auto readback = harness.Device->CreateBuffer(readbackDesc);
    auto fence = harness.Device->CreateFence();
    ASSERT_NE(readback, nullptr);
    ASSERT_NE(fence, nullptr);

    // The occluder is directly below the light, i.e. on the -Y face (index 3).
    auto copyList = harness.Device->CreateCommandList(RHICommandQueueType::Direct);
    ASSERT_NE(copyList, nullptr);
    ASSERT_TRUE(copyList->Reset());
    copyList->TransitionBarrier(
        cubeArray, RHIResourceState::ShaderResource, RHIResourceState::CopySource);
    copyList->CopyTextureToBuffer(
        cubeArray, *readback, 0, 0, size, size, 3);
    copyList->TransitionBarrier(
        cubeArray, RHIResourceState::CopySource, RHIResourceState::ShaderResource);
    ASSERT_TRUE(copyList->Close());
    const uint64_t fenceValue = fence->GetCompletedValue() + 1;
    harness.Context.GetQueue()->Execute(*copyList);
    harness.Context.GetQueue()->Signal(*fence, fenceValue);
    ASSERT_TRUE(fence->Wait(fenceValue));

    const auto* bytes = static_cast<const uint8_t*>(readback->Map());
    ASSERT_NE(bytes, nullptr);
    uint32_t casterTexels = 0;
    float minDepth = 1.0f;
    for (uint32_t y = 0; y < size; ++y)
    {
        for (uint32_t x = 0; x < size; ++x)
        {
            float depth = 1.0f;
            std::memcpy(&depth,
                bytes + static_cast<std::size_t>(y) * rowPitch + x * 4u, 4);
            if (depth > 0.0f && depth < 0.9999f)
            {
                ++casterTexels;
                minDepth = std::min(minDepth, depth);
            }
        }
    }
    readback->Unmap();
    EXPECT_GT(casterTexels, 20u)
        << "The -Y cube face must contain the occluder's depth";
    EXPECT_GT(minDepth, 0.5f);
    EXPECT_LT(minDepth, 0.99f);

    for (int i = 0; i < 3; ++i)
    {
        harness.Stage5Renderer.RenderFrame(
            camera, scene.Items, clearColor, { 0.0f, -1.0f, 0.0f, 0.0f },
            Vector4::Zero(), { 0.02f, 0.02f, 0.02f, 0.0f }, lights);
    }
    ASSERT_TRUE(harness.Context.Resize(960, 540));
    camera.SetAspect(960.0f / 540.0f);
    for (int i = 0; i < 3; ++i)
    {
        harness.Stage5Renderer.RenderFrame(
            camera, scene.Items, clearColor, { 0.0f, -1.0f, 0.0f, 0.0f },
            Vector4::Zero(), { 0.02f, 0.02f, 0.02f, 0.0f }, lights);
    }
    harness.Context.WaitForGPU();
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    harness.Stage5Renderer.SetPointLightShadowsEnabled(false);
    scene.Shutdown();
    harness.Shutdown();
}

} // namespace
