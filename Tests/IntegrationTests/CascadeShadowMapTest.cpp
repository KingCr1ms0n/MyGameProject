#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <tuple>
#include <vector>

#include "Core/Logging/Log.h"
#include "Core/Math/Matrix4x4.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Shadow/CascadeShadowMap.h"
#include "RenderProbe.h"

namespace
{

using namespace Aether;
using namespace Aether::Math;
using namespace Aether::RHI;
using namespace Aether::Renderer;
using namespace Aether::Test;

constexpr float kPi = 3.14159265358979323846f;
constexpr Vector4 kLight{ -0.50f, -0.80f, 0.30f, 0.0f };

struct CascadeHarness
{
    Win32Window Window;
    std::unique_ptr<RHIDevice> Device;
    RHIContext Context;
    Aether::Renderer::Renderer Stage5Renderer;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Cascade Shadow Map Test", 1280, 720))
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

Camera MakeCascadeCamera()
{
    Camera camera;
    camera.Position = { 0.0f, 4.5f, -7.5f };
    camera.LookAt({ 0.0f, 0.5f, 0.5f });
    camera.FovY = kPi / 4.0f;
    camera.NearZ = 2.0f;
    camera.FarZ = 100.0f;
    camera.SetAspect(1.0f);
    return camera;
}

struct CascadeScene
{
    PBRMaterial FloorMaterial;
    PBRMaterial CasterMaterial;
    std::vector<RenderItem> Items;

    bool Initialize(CascadeHarness& harness)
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
        // Plane faces -Z locally; rotate +90 deg about X so it faces +Y.
        // Large floor so the oblique camera's far rays still hit a receiver.
        floor.Model = Matrix4x4::Scaling(120.0f, 120.0f, 1.0f) *
                      Matrix4x4::RotationX(kPi * 0.5f);
        floor.NormalMatrix = floor.Model.NormalMatrix();

        // Three casters at increasing camera depths across the cascades.
        const std::array<std::tuple<float, float, float, float>, 3> casters{{
            { 0.55f,  0.0f, 1.0f, -3.0f },
            { 0.55f,  0.0f, 1.0f,  0.5f },
            { 0.55f,  0.0f, 1.0f,  3.5f }
        }};
        Items.push_back(floor);
        for (const auto& caster : casters)
        {
            RenderItem item;
            item.Mesh = &harness.Stage5Renderer.GetSphereMesh();
            item.PBR = &CasterMaterial;
            const float radius = std::get<0>(caster);
            const float x = std::get<1>(caster);
            const float y = std::get<2>(caster);
            const float z = std::get<3>(caster);
            item.Model = Matrix4x4::Scaling(radius, radius, radius) *
                         Matrix4x4::Translation(x, y, z);
            item.NormalMatrix = item.Model.NormalMatrix();
            Items.push_back(item);
        }
        return true;
    }

    void Shutdown()
    {
        CasterMaterial.Shutdown();
        FloorMaterial.Shutdown();
    }
};

PixelImage RenderCascadeScene(
    CascadeHarness& harness, CascadeScene& scene, RenderProbe& probe,
    const Camera& camera)
{
    constexpr float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    const Vector4 lightColor{ 1.0f, 1.0f, 1.0f, 0.0f };
    const Vector4 ambientLight{ 0.02f, 0.02f, 0.02f, 0.0f };
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, scene.Items, clearColor,
        kLight, lightColor, ambientLight);
    return probe.ReadPixels(harness.Context.GetFrameCount());
}

struct ShadowCoverage
{
    uint32_t DarkenedPixels = 0;
    uint32_t UpperDarkened = 0;  // y < 64: near casters
    uint32_t LowerDarkened = 0;  // y >= 64: far caster
    int32_t MaxDarkening = 0;
};

ShadowCoverage MeasureCoverage(const PixelImage& baseline, const PixelImage& shadowed)
{
    ShadowCoverage coverage;
    for (uint32_t y = 0; y < baseline.Height(); ++y)
    {
        for (uint32_t x = 0; x < baseline.Width(); ++x)
        {
            const int32_t delta = static_cast<int32_t>(baseline.At(x, y).R) -
                                  static_cast<int32_t>(shadowed.At(x, y).R);
            coverage.MaxDarkening = std::max(coverage.MaxDarkening, delta);
            if (delta > 20)
            {
                ++coverage.DarkenedPixels;
                if (y < baseline.Height() / 2u)
                {
                    ++coverage.UpperDarkened;
                }
                else
                {
                    ++coverage.LowerDarkened;
                }
            }
        }
    }
    return coverage;
}

TEST(CascadeShadowMap, ComputeSplitDistancesAreMonotonicAndHonorLambda)
{
    const auto practical = CascadeShadowMap::ComputeSplitDistances(2.0f, 32.0f, 3, 0.6f);
    EXPECT_GT(practical[0], 2.0f);
    EXPECT_LT(practical[0], practical[1]);
    EXPECT_LT(practical[1], practical[2]);
    EXPECT_FLOAT_EQ(practical[2], 32.0f);

    const auto logarithmic = CascadeShadowMap::ComputeSplitDistances(2.0f, 32.0f, 3, 0.0f);
    const auto linear = CascadeShadowMap::ComputeSplitDistances(2.0f, 32.0f, 3, 1.0f);
    EXPECT_LT(logarithmic[0], practical[0]);
    EXPECT_LT(practical[0], linear[0]);
    EXPECT_FLOAT_EQ(linear[0], 12.0f);
    EXPECT_FLOAT_EQ(linear[1], 22.0f);
    EXPECT_FLOAT_EQ(linear[2], 32.0f);

    const auto single = CascadeShadowMap::ComputeSplitDistances(2.0f, 32.0f, 1, 0.6f);
    EXPECT_FLOAT_EQ(single[0], 32.0f);
    EXPECT_FLOAT_EQ(single[1], 32.0f);

    const auto four = CascadeShadowMap::ComputeSplitDistances(0.5f, 64.0f, 4, 0.5f);
    for (uint32_t i = 1; i < 4; ++i)
    {
        EXPECT_GT(four[i], four[i - 1]);
    }
    EXPECT_FLOAT_EQ(four[3], 64.0f);
}

TEST(CascadeShadowMap, NearAndFarCastersCastShadowsWithinCascadeRange)
{
    CascadeHarness harness;
    ASSERT_TRUE(harness.Initialize());
    ASSERT_TRUE(harness.Stage5Renderer.GetCascadeShadowMap().IsInitialized());
    EXPECT_FALSE(harness.Stage5Renderer.IsCascadeShadowsEnabled());
    EXPECT_FALSE(harness.Stage5Renderer.IsShadowsEnabled());

    CascadeScene scene;
    ASSERT_TRUE(scene.Initialize(harness));
    const Camera camera = MakeCascadeCamera();
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), 128, 128);
    ASSERT_TRUE(probe.IsValid());

    CascadeShadowMapConfig config = harness.Stage5Renderer.GetCascadeShadowMap().GetConfig();
    config.CascadeCount = 3;
    config.Resolution = 512;
    config.MaxDistance = 16.0f;
    config.SplitLambda = 0.6f;

    harness.Stage5Renderer.SetCascadeShadowsEnabled(false);
    const PixelImage baseline = RenderCascadeScene(harness, scene, probe, camera);

    harness.Stage5Renderer.SetCascadeShadowsEnabled(true);
    harness.Stage5Renderer.SetCascadeShadowConfig(config);
    const PixelImage cascaded = RenderCascadeScene(harness, scene, probe, camera);
    const ShadowCoverage full = MeasureCoverage(baseline, cascaded);

    EXPECT_GT(full.DarkenedPixels, 100u)
        << "CSM must darken a visible region of the floor";
    EXPECT_GT(full.MaxDarkening, 40)
        << "Shadowed floor must be substantially darker than lit floor";
    EXPECT_GT(full.UpperDarkened, 20u)
        << "Far cascade casters must cast visible shadows";
    EXPECT_GT(full.LowerDarkened, 20u)
        << "Near cascade casters must cast visible shadows";

    // Truncating the cascade range to just past the camera near plane must
    // remove shadows on all casters, proving distance-based cascade selection.
    config.MaxDistance = 2.2f;
    harness.Stage5Renderer.SetCascadeShadowConfig(config);
    const PixelImage outOfRange = RenderCascadeScene(harness, scene, probe, camera);
    const ShadowCoverage clipped = MeasureCoverage(baseline, outOfRange);
    EXPECT_EQ(clipped.DarkenedPixels, 0u)
        << "Pixels beyond the last split must not sample cascades";

    // Re-enabling the full range restores shadows on both near and far casters.
    config.MaxDistance = 16.0f;
    harness.Stage5Renderer.SetCascadeShadowConfig(config);
    const PixelImage restored = RenderCascadeScene(harness, scene, probe, camera);
    const ShadowCoverage afterRestore = MeasureCoverage(baseline, restored);
    EXPECT_GT(afterRestore.UpperDarkened, 20u);
    EXPECT_GT(afterRestore.LowerDarkened, 20u);

    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    harness.Stage5Renderer.SetCascadeShadowsEnabled(false);
    scene.Shutdown();
    harness.Shutdown();
}

TEST(CascadeShadowMap, MoreCascadesSharpenNearShadowEdges)
{
    CascadeHarness harness;
    ASSERT_TRUE(harness.Initialize());
    CascadeScene scene;
    ASSERT_TRUE(scene.Initialize(harness));
    const Camera camera = MakeCascadeCamera();
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), 128, 128);
    ASSERT_TRUE(probe.IsValid());

    CascadeShadowMapConfig config = harness.Stage5Renderer.GetCascadeShadowMap().GetConfig();
    config.Resolution = 256;
    config.MaxDistance = 16.0f;
    config.CascadeCount = 1;
    config.PCFRadius = 1.25f;

    harness.Stage5Renderer.SetCascadeShadowsEnabled(false);
    const PixelImage baseline = RenderCascadeScene(harness, scene, probe, camera);

    harness.Stage5Renderer.SetCascadeShadowsEnabled(true);
    harness.Stage5Renderer.SetCascadeShadowConfig(config);
    const PixelImage singleCascade = RenderCascadeScene(harness, scene, probe, camera);

    config.CascadeCount = 3;
    harness.Stage5Renderer.SetCascadeShadowConfig(config);
    const PixelImage threeCascades = RenderCascadeScene(harness, scene, probe, camera);

    auto countPenumbra = [&baseline](const PixelImage& shadowed)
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
    };
    const uint32_t penumbraSingle = countPenumbra(singleCascade);
    const uint32_t penumbraThree = countPenumbra(threeCascades);
    EXPECT_LT(penumbraThree, penumbraSingle)
        << "Three cascades should give finer near-field shadow texels and a narrower penumbra";
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    harness.Stage5Renderer.SetCascadeShadowsEnabled(false);
    scene.Shutdown();
    harness.Shutdown();
}

TEST(CascadeShadowMap, DepthArrayReadbackAndOnScreenFramesResizeStayClean)
{
    CascadeHarness harness;
    ASSERT_TRUE(harness.Initialize());
    CascadeScene scene;
    ASSERT_TRUE(scene.Initialize(harness));

    CascadeShadowMapConfig config = harness.Stage5Renderer.GetCascadeShadowMap().GetConfig();
    config.CascadeCount = 3;
    config.Resolution = 256;
    config.MaxDistance = 16.0f;
    harness.Stage5Renderer.SetCascadeShadowsEnabled(true);
    harness.Stage5Renderer.SetCascadeShadowConfig(config);

    Camera camera = MakeCascadeCamera();
    camera.SetAspect(16.0f / 9.0f);
    constexpr float clearColor[4] = { 0.02f, 0.03f, 0.05f, 1.0f };
    for (int i = 0; i < 3; ++i)
    {
        harness.Stage5Renderer.RenderFrame(
            camera, scene.Items, clearColor, kLight,
            { 1.0f, 1.0f, 1.0f, 0.0f }, { 0.02f, 0.02f, 0.02f, 0.0f });
    }
    harness.Context.WaitForGPU();

    auto& arrayTexture = harness.Stage5Renderer.GetCascadeShadowMap().GetTexture();
    const uint32_t size = arrayTexture.GetWidth();
    const uint32_t rowPitch = (size * 4u + 255u) & ~255u;
    RHIBufferDesc readbackDesc{};
    readbackDesc.SizeInBytes = static_cast<uint64_t>(rowPitch) * size;
    readbackDesc.Usage = RHIBufferUsage::CopyDest | RHIBufferUsage::Readback;
    readbackDesc.CPUAccessible = true;
    auto readback = harness.Device->CreateBuffer(readbackDesc);
    auto fence = harness.Device->CreateFence();
    ASSERT_NE(readback, nullptr);
    ASSERT_NE(fence, nullptr);

    // Each cascade depth slice is readable via subresourceIndex = slice index.
    std::array<float, kMaxCascadeCount> centerDepths{};
    for (uint32_t cascade = 0; cascade < config.CascadeCount; ++cascade)
    {
        auto copyList = harness.Device->CreateCommandList(RHICommandQueueType::Direct);
        ASSERT_NE(copyList, nullptr);
        ASSERT_TRUE(copyList->Reset());
        copyList->TransitionBarrier(
            arrayTexture, RHIResourceState::ShaderResource, RHIResourceState::CopySource);
        copyList->CopyTextureToBuffer(
            arrayTexture, *readback, 0, 0, size, size, cascade);
        copyList->TransitionBarrier(
            arrayTexture, RHIResourceState::CopySource, RHIResourceState::ShaderResource);
        ASSERT_TRUE(copyList->Close());

        const uint64_t fenceValue = fence->GetCompletedValue() + 1;
        harness.Context.GetQueue()->Execute(*copyList);
        harness.Context.GetQueue()->Signal(*fence, fenceValue);
        ASSERT_TRUE(fence->Wait(fenceValue));

        const auto* bytes = static_cast<const uint8_t*>(readback->Map());
        ASSERT_NE(bytes, nullptr);
        uint32_t casterTexels = 0;
        float minDepth = 1.0f;
        float maxDepth = 0.0f;
        for (uint32_t y = 0; y < size; ++y)
        {
            for (uint32_t x = 0; x < size; ++x)
            {
                float depth = 1.0f;
                std::memcpy(&depth, bytes + static_cast<std::size_t>(y) * rowPitch + x * 4u, 4);
                if (depth > 0.0f && depth < 0.9999f)
                {
                    ++casterTexels;
                    minDepth = std::min(minDepth, depth);
                    maxDepth = std::max(maxDepth, depth);
                }
            }
        }
        std::memcpy(&centerDepths[cascade],
            bytes + static_cast<std::size_t>(size / 2u) * rowPitch + (size / 2u) * 4u, 4);
        readback->Unmap();
        EXPECT_GT(casterTexels, 0u)
            << "Cascade " << cascade << " must contain caster depth";
        EXPECT_GT(maxDepth - minDepth, 0.001f)
            << "Cascade " << cascade << " must contain depth variation";
    }
    EXPECT_GT(std::abs(centerDepths[0] - centerDepths[2]), 0.001f)
        << "Different cascades must store independent depth transforms";

    for (int i = 0; i < 3; ++i)
    {
        harness.Stage5Renderer.RenderFrame(
            camera, scene.Items, clearColor, kLight,
            { 1.0f, 1.0f, 1.0f, 0.0f }, { 0.02f, 0.02f, 0.02f, 0.0f });
    }
    ASSERT_TRUE(harness.Context.Resize(960, 540));
    camera.SetAspect(960.0f / 540.0f);
    for (int i = 0; i < 3; ++i)
    {
        harness.Stage5Renderer.RenderFrame(
            camera, scene.Items, clearColor, kLight,
            { 1.0f, 1.0f, 1.0f, 0.0f }, { 0.02f, 0.02f, 0.02f, 0.0f });
    }
    harness.Context.WaitForGPU();
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    harness.Stage5Renderer.SetCascadeShadowsEnabled(false);
    scene.Shutdown();
    harness.Shutdown();
}

} // namespace
