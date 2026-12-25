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

struct IBLHarness
{
    Win32Window Window;
    std::unique_ptr<RHIDevice> Device;
    RHIContext Context;
    Aether::Renderer::Renderer Stage5Renderer;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine IBL Test", 1280, 720))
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

std::vector<uint16_t> MakeHemisphereCube(
    uint32_t faceSize, const Vector3& upper, const Vector3& lower)
{
    std::vector<uint16_t> faces(static_cast<std::size_t>(6) * faceSize * faceSize * 4);
    for (uint32_t face = 0; face < 6; ++face)
    {
        for (uint32_t y = 0; y < faceSize; ++y)
        {
            const float v = 1.0f - (static_cast<float>(y) + 0.5f) * 2.0f / faceSize;
            for (uint32_t x = 0; x < faceSize; ++x)
            {
                const float u = (static_cast<float>(x) + 0.5f) * 2.0f / faceSize - 1.0f;
                const Vector3 direction = EnvironmentMap::FaceDirection(face, u, v);
                const Vector3 color = direction.Y >= 0.0f ? upper : lower;
                const std::size_t offset =
                    ((static_cast<std::size_t>(face) * faceSize + y) * faceSize + x) * 4;
                faces[offset + 0] = EnvironmentMap::FloatToHalf(color.X);
                faces[offset + 1] = EnvironmentMap::FloatToHalf(color.Y);
                faces[offset + 2] = EnvironmentMap::FloatToHalf(color.Z);
                faces[offset + 3] = EnvironmentMap::FloatToHalf(1.0f);
            }
        }
    }
    return faces;
}

// One bright HDR face (-Z, the direction reflected by the center of a sphere
// viewed from -Z) and dim faces elsewhere, to expose roughness mip filtering.
std::vector<uint16_t> MakeBrightBackFaceCube(uint32_t faceSize, uint32_t brightFace = 5)
{
    std::vector<uint16_t> faces(static_cast<std::size_t>(6) * faceSize * faceSize * 4);
    for (uint32_t face = 0; face < 6; ++face)
    {
        const float brightness = (face == brightFace) ? 1.0f : 0.02f;
        for (uint32_t i = 0; i < faceSize * faceSize; ++i)
        {
            const std::size_t offset = (face * faceSize * faceSize + i) * 4;
            faces[offset + 0] = EnvironmentMap::FloatToHalf(brightness);
            faces[offset + 1] = EnvironmentMap::FloatToHalf(brightness);
            faces[offset + 2] = EnvironmentMap::FloatToHalf(brightness);
            faces[offset + 3] = EnvironmentMap::FloatToHalf(1.0f);
        }
    }
    return faces;
}

Camera MakeTestCamera()
{
    Camera camera;
    camera.Position = { 0.0f, 0.0f, -5.0f };
    camera.LookAt(Vector3::Zero());
    camera.SetAspect(1.0f);
    return camera;
}

PixelImage RenderSphere(
    IBLHarness& harness, RenderProbe& probe,
    const PBRMaterial& material, float iblIntensity = -1.0f)
{
    const float previousIntensity = harness.Stage5Renderer.GetIBLIntensity();
    if (iblIntensity >= 0.0f)
    {
        harness.Stage5Renderer.SetIBLIntensity(iblIntensity);
    }

    RenderItem item;
    item.Mesh = &harness.Stage5Renderer.GetSphereMesh();
    item.PBR = &material;
    item.Model = Matrix4x4::Identity();
    item.NormalMatrix = Matrix4x4::Identity();

    constexpr float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    const Vector4 noLight{ 0.0f, 0.0f, 0.0f, 0.0f };
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), MakeTestCamera(), { item }, clearColor,
        { 0.0f, 0.0f, 1.0f, 0.0f }, noLight, noLight);
    const PixelImage image = probe.ReadPixels(harness.Context.GetFrameCount());

    if (iblIntensity >= 0.0f)
    {
        harness.Stage5Renderer.SetIBLIntensity(previousIntensity);
    }
    return image;
}

TEST(IBL, DiffuseIrradianceFollowsEnvironmentHemisphere)
{
    IBLHarness harness;
    ASSERT_TRUE(harness.Initialize());
    auto uploadFence = harness.Device->CreateFence();
    ASSERT_NE(uploadFence, nullptr);

    const auto faces = MakeHemisphereCube(
        32, { 1.4f, 0.05f, 0.05f }, { 0.05f, 1.4f, 0.05f });
    EnvironmentMap environment;
    ASSERT_TRUE(environment.Initialize(
        *harness.Device, *harness.Context.GetQueue(), *uploadFence,
        32, faces.data(), faces.size(), "IBLHemisphereCube"));
    ASSERT_TRUE(harness.Stage5Renderer.SetEnvironmentMap(&environment));
    EXPECT_FLOAT_EQ(harness.Stage5Renderer.GetIBLIntensity(), 1.0f);
    EXPECT_TRUE(harness.Stage5Renderer.GetIBLMap().HasGenerated());

    PBRMaterial material;
    PBRMaterialDesc materialDesc{};
    materialDesc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
    materialDesc.DepthStencilFormat = RHIFormat::D32_FLOAT;
    PBRMaterialParams params;
    params.BaseColor = Vector4::One();
    params.Metallic = 0.0f;
    params.Roughness = 0.9f;
    ASSERT_TRUE(material.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, materialDesc, params));

    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), 128, 128);
    ASSERT_TRUE(probe.IsValid());
    const PixelImage image = RenderSphere(harness, probe, material);

    const Pixel upper = image.At(64, 36); // normal tilted toward +Y
    const Pixel lower = image.At(64, 92); // normal tilted toward -Y
    EXPECT_GT(upper.R, upper.G + 40u)
        << "Upper hemisphere of the sphere must receive red irradiance";
    EXPECT_GT(lower.G, lower.R + 40u)
        << "Lower hemisphere of the sphere must receive green irradiance";
    EXPECT_GT(upper.R, 90u) << "Diffuse IBL must visibly light the dielectric";
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    material.Shutdown();
    harness.Stage5Renderer.SetEnvironmentMap(nullptr);
    environment.Shutdown();
    harness.Shutdown();
}

TEST(IBL, SpecularPrefilterUsesRoughnessMipAndHDRRadiance)
{
    IBLHarness harness;
    ASSERT_TRUE(harness.Initialize());
    auto uploadFence = harness.Device->CreateFence();
    ASSERT_NE(uploadFence, nullptr);

    const auto faces = MakeBrightBackFaceCube(32);
    EnvironmentMap environment;
    ASSERT_TRUE(environment.Initialize(
        *harness.Device, *harness.Context.GetQueue(), *uploadFence,
        32, faces.data(), faces.size(), "IBLSpecularCube"));
    ASSERT_TRUE(harness.Stage5Renderer.SetEnvironmentMap(&environment));

    PBRMaterial smoothMaterial;
    PBRMaterial roughMaterial;
    PBRMaterialDesc materialDesc{};
    materialDesc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
    materialDesc.DepthStencilFormat = RHIFormat::D32_FLOAT;
    PBRMaterialParams params;
    params.BaseColor = { 0.9f, 0.9f, 0.9f, 1.0f };
    params.Metallic = 1.0f;
    params.Roughness = 0.05f;
    ASSERT_TRUE(smoothMaterial.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, materialDesc, params));
    params.Roughness = 1.0f;
    ASSERT_TRUE(roughMaterial.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, materialDesc, params));

    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), 128, 128);
    ASSERT_TRUE(probe.IsValid());

    // Without IBL a metal with no direct lights stays black.
    const PixelImage disabled = RenderSphere(
        harness, probe, smoothMaterial, 0.0f);
    EXPECT_LT(disabled.At(64, 64).R, 4u);

    const PixelImage smooth = RenderSphere(
        harness, probe, smoothMaterial, 1.0f);
    const PixelImage rough = RenderSphere(
        harness, probe, roughMaterial, 1.0f);
    EXPECT_GT(smooth.At(64, 64).R, 180u)
        << "Smooth metal must reflect the bright HDR -Z face";
    EXPECT_GT(smooth.At(64, 64).R, rough.At(64, 64).R + 80u)
        << "Higher roughness must sample a blurrier, dimmer prefiltered mip";
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    roughMaterial.Shutdown();
    smoothMaterial.Shutdown();
    harness.Stage5Renderer.SetEnvironmentMap(nullptr);
    environment.Shutdown();
    harness.Shutdown();
}

TEST(IBL, IntensityScalesAndEnvironmentSwitchRegeneratesMaps)
{
    IBLHarness harness;
    ASSERT_TRUE(harness.Initialize());
    auto uploadFence = harness.Device->CreateFence();
    ASSERT_NE(uploadFence, nullptr);

    const auto redGreen = MakeHemisphereCube(
        32, { 1.4f, 0.05f, 0.05f }, { 0.05f, 1.4f, 0.05f });
    const auto blueYellow = MakeHemisphereCube(
        32, { 0.05f, 0.05f, 1.4f }, { 1.4f, 1.4f, 0.05f });
    EnvironmentMap environmentA;
    EnvironmentMap environmentB;
    ASSERT_TRUE(environmentA.Initialize(
        *harness.Device, *harness.Context.GetQueue(), *uploadFence,
        32, redGreen.data(), redGreen.size(), "IBLRedGreen"));
    ASSERT_TRUE(environmentB.Initialize(
        *harness.Device, *harness.Context.GetQueue(), *uploadFence,
        32, blueYellow.data(), blueYellow.size(), "IBLBlueYellow"));

    PBRMaterial material;
    PBRMaterialDesc materialDesc{};
    materialDesc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
    materialDesc.DepthStencilFormat = RHIFormat::D32_FLOAT;
    PBRMaterialParams params;
    params.BaseColor = Vector4::One();
    params.Metallic = 0.0f;
    params.Roughness = 0.9f;
    ASSERT_TRUE(material.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, materialDesc, params));

    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), 128, 128);
    ASSERT_TRUE(probe.IsValid());

    ASSERT_TRUE(harness.Stage5Renderer.SetEnvironmentMap(&environmentA));
    const PixelImage full = RenderSphere(harness, probe, material);
    const PixelImage half = RenderSphere(harness, probe, material, 0.4f);
    EXPECT_LT(half.At(64, 36).R + 20u, full.At(64, 36).R)
        << "Lower IBL intensity must reduce diffuse irradiance";
    EXPECT_GT(full.At(64, 36).R, full.At(64, 36).G + 40u);

    ASSERT_TRUE(harness.Stage5Renderer.SetEnvironmentMap(&environmentB));
    const PixelImage switched = RenderSphere(harness, probe, material, 1.0f);
    EXPECT_GT(switched.At(64, 36).B, switched.At(64, 36).R + 40u)
        << "Switching environment map must regenerate the irradiance cube";
    EXPECT_GT(switched.At(64, 92).R, switched.At(64, 92).B + 40u)
        << "Lower hemisphere must follow the new ground color";

    harness.Stage5Renderer.SetEnvironmentMap(nullptr);
    const PixelImage disabled = RenderSphere(harness, probe, material);
    EXPECT_LT(disabled.At(64, 64).R, 4u)
        << "Clearing the environment map must disable IBL";

    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);
    material.Shutdown();
    environmentB.Shutdown();
    environmentA.Shutdown();
    harness.Shutdown();
}

TEST(IBL, ProceduralSkyOnScreenFramesAndResizeStayClean)
{
    IBLHarness harness;
    ASSERT_TRUE(harness.Initialize());
    auto uploadFence = harness.Device->CreateFence();
    ASSERT_NE(uploadFence, nullptr);

    const auto sky = EnvironmentMap::CreateProceduralSky(64);
    EnvironmentMap environment;
    ASSERT_TRUE(environment.Initialize(
        *harness.Device, *harness.Context.GetQueue(), *uploadFence,
        64, sky.data(), sky.size(), "IBLProceduralSky"));
    ASSERT_TRUE(harness.Stage5Renderer.SetEnvironmentMap(&environment));

    PBRMaterial material;
    PBRMaterialDesc materialDesc{};
    materialDesc.ColorTargetFormat =
        harness.Context.GetSwapChain()->GetFormat();
    materialDesc.DepthStencilFormat = RHIFormat::D32_FLOAT;
    PBRMaterialParams params;
    params.BaseColor = { 0.85f, 0.65f, 0.25f, 1.0f };
    params.Metallic = 1.0f;
    params.Roughness = 0.2f;
    ASSERT_TRUE(material.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, materialDesc, params));

    Camera camera = MakeTestCamera();
    camera.SetAspect(16.0f / 9.0f);
    RenderItem item;
    item.Mesh = &harness.Stage5Renderer.GetSphereMesh();
    item.PBR = &material;
    item.Model = Matrix4x4::Identity();
    item.NormalMatrix = Matrix4x4::Identity();

    constexpr float clearColor[4] = { 0.02f, 0.03f, 0.05f, 1.0f };
    for (int i = 0; i < 4; ++i)
    {
        harness.Stage5Renderer.RenderFrame(camera, { item }, clearColor);
    }
    ASSERT_TRUE(harness.Context.Resize(960, 540));
    camera.SetAspect(960.0f / 540.0f);
    for (int i = 0; i < 4; ++i)
    {
        harness.Stage5Renderer.RenderFrame(camera, { item }, clearColor);
    }
    harness.Context.WaitForGPU();
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    material.Shutdown();
    harness.Stage5Renderer.SetEnvironmentMap(nullptr);
    environment.Shutdown();
    harness.Shutdown();
}

} // namespace
