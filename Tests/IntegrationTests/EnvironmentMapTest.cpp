#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "Core/Logging/Log.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/Transform.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "Renderer/Texture/EnvironmentMap.h"
#include "RenderProbe.h"

namespace
{

using namespace Aether;
using namespace Aether::Math;
using namespace Aether::RHI;
using namespace Aether::Renderer;
using namespace Aether::Test;

struct EnvironmentHarness
{
    Win32Window Window;
    std::unique_ptr<RHIDevice> Device;
    RHIContext Context;
    Aether::Renderer::Renderer Stage5Renderer;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Environment Map Test", 1280, 720))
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

uint32_t MaxChannelDifference(
    const PixelImage& a, const PixelImage& b,
    uint32_t x0 = 0, uint32_t y0 = 0, uint32_t x1 = 0, uint32_t y1 = 0)
{
    if (x1 == 0 && y1 == 0)
    {
        x1 = a.Width();
        y1 = a.Height();
    }
    uint32_t worst = 0;
    for (uint32_t y = y0; y < y1; ++y)
    {
        for (uint32_t x = x0; x < x1; ++x)
        {
            const Pixel pa = a.At(x, y);
            const Pixel pb = b.At(x, y);
            worst = std::max<uint32_t>(worst,
                std::max<uint32_t>(std::abs(static_cast<int>(pa.R) - static_cast<int>(pb.R)),
                    std::max<uint32_t>(
                        std::abs(static_cast<int>(pa.G) - static_cast<int>(pb.G)),
                        std::abs(static_cast<int>(pa.B) - static_cast<int>(pb.B)))));
        }
    }
    return worst;
}

// Six distinct linear colors, one per cube face (+X, -X, +Y, -Y, +Z, -Z).
std::vector<uint16_t> MakeFaceColorCube(uint32_t faceSize)
{
    const float faceColors[6][4] = {
        { 0.90f, 0.10f, 0.10f, 1.0f }, // +X red
        { 0.10f, 0.90f, 0.10f, 1.0f }, // -X green
        { 0.10f, 0.10f, 0.90f, 1.0f }, // +Y blue
        { 0.90f, 0.90f, 0.10f, 1.0f }, // -Y yellow
        { 0.10f, 0.90f, 0.90f, 1.0f }, // +Z cyan
        { 0.90f, 0.10f, 0.90f, 1.0f }  // -Z magenta
    };
    std::vector<uint16_t> faces(6u * faceSize * faceSize * 4u);
    for (uint32_t face = 0; face < 6; ++face)
    {
        for (uint32_t i = 0; i < faceSize * faceSize; ++i)
        {
            const std::size_t offset = (face * faceSize * faceSize + i) * 4;
            for (uint32_t c = 0; c < 4; ++c)
            {
                faces[offset + c] = EnvironmentMap::FloatToHalf(faceColors[face][c]);
            }
        }
    }
    return faces;
}

Camera MakeDirectionCamera(float yaw, float pitch)
{
    Camera camera;
    camera.Position = Vector3::Zero();
    camera.Yaw = yaw;
    camera.Pitch = pitch;
    camera.FovY = Math::kPi / 3.0f;
    camera.SetAspect(1.0f);
    return camera;
}

PixelImage RenderSkybox(
    EnvironmentHarness& harness, RenderProbe& probe, const Camera& camera)
{
    constexpr float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, {}, clearColor);
    return probe.ReadPixels(harness.Context.GetFrameCount());
}

TEST(EnvironmentMap, CubeFaceDirectionAndProceduralSkyAreConsistent)
{
    const Vector3 expected[6] = {
        {  1.0f, 0.0f, 0.0f },
        { -1.0f, 0.0f, 0.0f },
        {  0.0f, 1.0f, 0.0f },
        {  0.0f,-1.0f, 0.0f },
        {  0.0f, 0.0f, 1.0f },
        {  0.0f, 0.0f,-1.0f }
    };
    for (uint32_t face = 0; face < 6; ++face)
    {
        const Vector3 direction = EnvironmentMap::FaceDirection(face, 0.0f, 0.0f);
        EXPECT_NEAR(direction.X, expected[face].X, 1e-4f);
        EXPECT_NEAR(direction.Y, expected[face].Y, 1e-4f);
        EXPECT_NEAR(direction.Z, expected[face].Z, 1e-4f);
    }

    // Half-float round trip for representative linear and HDR values.
    for (const float value : { 0.0f, 0.25f, 0.62f, 1.0f, 6.0f, 12.0f })
    {
        const uint16_t half = EnvironmentMap::FloatToHalf(value);
        const uint32_t sign = (half >> 15) & 1u;
        const uint32_t exponent = (half >> 10) & 0x1Fu;
        const uint32_t mantissa = half & 0x3FFu;
        const float decoded = (exponent == 0)
            ? (mantissa / 1024.0f) * std::ldexp(1.0f, -14)
            : std::ldexp(1.0f + mantissa / 1024.0f, static_cast<int>(exponent) - 15);
        EXPECT_NEAR(sign ? -decoded : decoded, value, value * 0.002f + 0.001f);
    }

    const auto sky = EnvironmentMap::CreateProceduralSky(32);
    ASSERT_EQ(sky.size(), 6u * 32u * 32u * 4u);
    // Sun disk should be encoded as HDR (> 1.0) in half-float somewhere in the cube.
    uint16_t brightestHalf = 0;
    for (std::size_t i = 0; i < sky.size(); i += 4)
    {
        if (sky[i] > brightestHalf)
        {
            brightestHalf = sky[i];
        }
    }
    EXPECT_GT((brightestHalf >> 10) & 0x1Fu, 15u)
        << "Procedural sky sun must be stored as HDR radiance";

    EnvironmentHarness harness;
    ASSERT_TRUE(harness.Initialize());
    auto uploadFence = harness.Device->CreateFence();
    ASSERT_NE(uploadFence, nullptr);

    EnvironmentMap environment;
    ASSERT_TRUE(environment.Initialize(
        *harness.Device, *harness.Context.GetQueue(), *uploadFence,
        32, sky.data(), sky.size(), "ProceduralSky"));
    EXPECT_EQ(environment.GetFaceSize(), 32u);
    EXPECT_TRUE(environment.GetSRV().Valid);
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    environment.Shutdown();
    harness.Shutdown();
}

TEST(EnvironmentMap, SkyboxSamplesAllSixCubeFacesByViewDirection)
{
    EnvironmentHarness harness;
    ASSERT_TRUE(harness.Initialize());
    auto uploadFence = harness.Device->CreateFence();
    ASSERT_NE(uploadFence, nullptr);

    const std::vector<uint16_t> faces = MakeFaceColorCube(32);
    EnvironmentMap environment;
    ASSERT_TRUE(environment.Initialize(
        *harness.Device, *harness.Context.GetQueue(), *uploadFence,
        32, faces.data(), faces.size(), "FaceColorCube"));
    harness.Stage5Renderer.SetEnvironmentMap(&environment);

    constexpr uint32_t kSize = 128;
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), kSize, kSize);
    ASSERT_TRUE(probe.IsValid());

    struct DirectionCase
    {
        const char* Name;
        float Yaw;
        float Pitch;
        Pixel Expected;
    };
    const DirectionCase cases[] = {
        { "+Z",  0.0f,       0.0f,      {  26, 230, 230, 255 } },
        { "-Z",  Math::kPi,  0.0f,      { 230,  26, 230, 255 } },
        { "+X",  Math::kHalfPi, 0.0f,   { 230,  26,  26, 255 } },
        { "-X", -Math::kHalfPi, 0.0f,   {  26, 230,  26, 255 } },
        { "+Y",  0.0f,       1.25f,     {  26,  26, 230, 255 } },
        { "-Y",  0.0f,      -1.25f,     { 230, 230,  26, 255 } }
    };
    for (const DirectionCase& testCase : cases)
    {
        const PixelImage image = RenderSkybox(
            harness, probe, MakeDirectionCamera(testCase.Yaw, testCase.Pitch));
        const Pixel center = image.At(kSize / 2, kSize / 2);
        EXPECT_NEAR(center.R, testCase.Expected.R, 4u) << testCase.Name << " R";
        EXPECT_NEAR(center.G, testCase.Expected.G, 4u) << testCase.Name << " G";
        EXPECT_NEAR(center.B, testCase.Expected.B, 4u) << testCase.Name << " B";
    }

    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);
    harness.Stage5Renderer.SetEnvironmentMap(nullptr);
    environment.Shutdown();
    harness.Shutdown();
}

TEST(EnvironmentMap, SkyboxFillsBackgroundBehindGeometryAndHonorsExposure)
{
    EnvironmentHarness harness;
    ASSERT_TRUE(harness.Initialize());
    auto uploadFence = harness.Device->CreateFence();
    ASSERT_NE(uploadFence, nullptr);

    const auto sky = EnvironmentMap::CreateProceduralSky(64);
    EnvironmentMap environment;
    ASSERT_TRUE(environment.Initialize(
        *harness.Device, *harness.Context.GetQueue(), *uploadFence,
        64, sky.data(), sky.size(), "ShowcaseSky"));

    PBRMaterial material;
    PBRMaterialDesc materialDesc{};
    materialDesc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
    materialDesc.DepthStencilFormat = RHIFormat::D32_FLOAT;
    PBRMaterialParams params;
    params.BaseColor = { 0.85f, 0.25f, 0.20f, 1.0f };
    params.Metallic = 0.0f;
    params.Roughness = 0.4f;
    ASSERT_TRUE(material.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, materialDesc, params));

    Camera camera;
    camera.Position = { 0.0f, 0.0f, -5.0f };
    camera.SetAspect(1.0f);
    camera.LookAt(Vector3::Zero());

    Transform transform;
    transform.Position = { 0.0f, 0.0f, 3.0f };
    RenderItem sphere;
    sphere.Mesh = &harness.Stage5Renderer.GetSphereMesh();
    sphere.PBR = &material;
    sphere.Model = transform.GetWorldMatrix();
    sphere.NormalMatrix = transform.GetNormalMatrix();

    constexpr float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    const Vector4 noLight{ 0.0f, 0.0f, 0.0f, 0.0f };
    constexpr uint32_t kSize = 128;
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), kSize, kSize);

    // Baseline: no environment map, clear color remains in the background.
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, { sphere }, clearColor,
        { 0.0f, 0.0f, 1.0f, 0.0f }, { 1.0f, 1.0f, 1.0f, 0.0f }, noLight);
    const PixelImage baseline = probe.ReadPixels(harness.Context.GetFrameCount());
    EXPECT_EQ(baseline.At(4, 4).R, 0u);
    EXPECT_GT(baseline.At(64, 64).R, 60u) << "Sphere should be visible in the center";

    // With the environment map, the skybox fills only the background; the
    // sphere drawn afterward must still occlude it at the center. Disable IBL
    // here so this test isolates skybox compositing from IBL lighting.
    harness.Stage5Renderer.SetEnvironmentMap(&environment);
    harness.Stage5Renderer.SetIBLIntensity(0.0f);
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, { sphere }, clearColor,
        { 0.0f, 0.0f, 1.0f, 0.0f }, { 1.0f, 1.0f, 1.0f, 0.0f }, noLight);
    const PixelImage withSky = probe.ReadPixels(harness.Context.GetFrameCount());
    EXPECT_GT(withSky.At(4, 4).B, baseline.At(4, 4).B + 100u)
        << "Skybox must replace the clear color in background pixels";
    EXPECT_LE(MaxChannelDifference(baseline, withSky, 56, 56, 72, 72), 4u)
        << "Skybox must not change foreground geometry pixels";

    // Exposure scales the background radiance without affecting geometry.
    harness.Stage5Renderer.SetSkyboxExposure(0.4f);
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, { sphere }, clearColor,
        { 0.0f, 0.0f, 1.0f, 0.0f }, { 1.0f, 1.0f, 1.0f, 0.0f }, noLight);
    const PixelImage dimSky = probe.ReadPixels(harness.Context.GetFrameCount());
    EXPECT_LT(dimSky.At(4, 4).B, withSky.At(4, 4).B - 50u)
        << "Lower exposure must darken the skybox";
    EXPECT_EQ(dimSky.At(64, 64).R, withSky.At(64, 64).R)
        << "Skybox exposure must not alter foreground geometry";

    harness.Stage5Renderer.SetSkyboxExposure(1.0f);
    harness.Stage5Renderer.SetEnvironmentMap(nullptr);
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, { sphere }, clearColor,
        { 0.0f, 0.0f, 1.0f, 0.0f }, { 1.0f, 1.0f, 1.0f, 0.0f }, noLight);
    const PixelImage restored = probe.ReadPixels(harness.Context.GetFrameCount());
    EXPECT_LE(MaxChannelDifference(baseline, restored), 1u)
        << "Clearing the environment map must restore the clear color";

    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);
    material.Shutdown();
    environment.Shutdown();
    harness.Shutdown();
}

TEST(EnvironmentMap, OnScreenFramesAndResizeStayClean)
{
    EnvironmentHarness harness;
    ASSERT_TRUE(harness.Initialize());
    auto uploadFence = harness.Device->CreateFence();
    ASSERT_NE(uploadFence, nullptr);

    const auto sky = EnvironmentMap::CreateProceduralSky(64);
    EnvironmentMap environment;
    ASSERT_TRUE(environment.Initialize(
        *harness.Device, *harness.Context.GetQueue(), *uploadFence,
        64, sky.data(), sky.size(), "OnScreenSky"));
    harness.Stage5Renderer.SetEnvironmentMap(&environment);

    Camera camera;
    camera.Position = { 0.0f, 0.0f, -8.5f };
    camera.LookAt(Vector3::Zero());
    camera.SetAspect(16.0f / 9.0f);

    constexpr float clearColor[4] = { 0.02f, 0.03f, 0.05f, 1.0f };
    for (int i = 0; i < 4; ++i)
    {
        harness.Stage5Renderer.RenderFrame(camera, {}, clearColor);
    }
    ASSERT_TRUE(harness.Context.Resize(960, 540));
    camera.SetAspect(960.0f / 540.0f);
    for (int i = 0; i < 4; ++i)
    {
        harness.Stage5Renderer.RenderFrame(camera, {}, clearColor);
    }
    harness.Context.WaitForGPU();
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    harness.Stage5Renderer.SetEnvironmentMap(nullptr);
    environment.Shutdown();
    harness.Shutdown();
}

} // namespace
