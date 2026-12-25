#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "Core/Logging/Log.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Lighting/Light.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/Transform.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "Renderer/Texture/Texture2D.h"
#include "RenderProbe.h"

namespace
{

using namespace Aether;
using namespace Aether::Math;
using namespace Aether::RHI;
using namespace Aether::Renderer;
using namespace Aether::Test;

struct LightingHarness
{
    Win32Window Window;
    std::unique_ptr<RHIDevice> Device;
    RHIContext Context;
    Aether::Renderer::Renderer Stage5Renderer;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Stage 5 Lighting Test", 1280, 720))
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

PBRMaterialDesc MakePBRDesc(const Texture2D* normalTexture = nullptr)
{
    PBRMaterialDesc desc{};
    desc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
    desc.DepthStencilFormat = RHIFormat::D32_FLOAT;
    desc.NormalTexture = normalTexture;
    return desc;
}

PBRMaterialParams MakeParams()
{
    PBRMaterialParams params;
    params.BaseColor = { 0.8f, 0.8f, 0.8f, 1.0f };
    params.Metallic = 0.0f;
    params.Roughness = 0.5f;
    return params;
}

Camera MakePlaneCamera()
{
    Camera camera;
    camera.Position = { 0.0f, 0.0f, -3.0f };
    camera.SetAspect(1.0f);
    camera.LookAt(Vector3::Zero());
    return camera;
}

RenderItem MakePlaneItem(const Mesh& plane, const PBRMaterial& material)
{
    RenderItem item;
    item.Mesh = &plane;
    item.PBR = &material;
    return item;
}

PixelImage RenderPlane(
    LightingHarness& harness, RenderProbe& probe, const PBRMaterial& material,
    const std::vector<Light>& lights,
    const Vector4& directionalDirection = { 0.0f, 0.0f, 1.0f, 0.0f },
    const Vector4& directionalColor = { 0.0f, 0.0f, 0.0f, 0.0f })
{
    constexpr float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    const Vector4 noAmbient{ 0.0f, 0.0f, 0.0f, 0.0f };
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), MakePlaneCamera(),
        { MakePlaneItem(harness.Stage5Renderer.GetPlaneMesh(), material) },
        clearColor, directionalDirection, directionalColor, noAmbient, lights);
    return probe.ReadPixels(harness.Context.GetFrameCount());
}

uint32_t MaxChannelDifference(const PixelImage& a, const PixelImage& b)
{
    uint32_t worst = 0;
    for (uint32_t y = 0; y < a.Height(); ++y)
    {
        for (uint32_t x = 0; x < a.Width(); ++x)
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

std::vector<uint8_t> MakeConstantNormalMap(uint32_t size, float nx, float ny)
{
    const float nz = std::sqrt(std::max(0.0f, 1.0f - nx * nx - ny * ny));
    const auto encode = [](float component) -> uint8_t
    {
        return static_cast<uint8_t>(std::lround((component * 0.5f + 0.5f) * 255.0f));
    };
    std::vector<uint8_t> pixels(static_cast<std::size_t>(size) * size * 4);
    for (std::size_t i = 0; i < pixels.size(); i += 4)
    {
        pixels[i] = encode(nx);
        pixels[i + 1] = encode(ny);
        pixels[i + 2] = encode(nz);
        pixels[i + 3] = 255;
    }
    return pixels;
}

std::vector<uint8_t> MakeRidgedNormalMap(uint32_t size)
{
    std::vector<uint8_t> pixels(static_cast<std::size_t>(size) * size * 4);
    for (uint32_t y = 0; y < size; ++y)
    {
        for (uint32_t x = 0; x < size; ++x)
        {
            const float u = static_cast<float>(x) / size;
            const float nx = 0.65f * std::sin(2.0f * Math::kPi * 4.0f * u);
            const float nz = std::sqrt(std::max(0.0f, 1.0f - nx * nx));
            const std::size_t offset = (static_cast<std::size_t>(y) * size + x) * 4;
            pixels[offset] = static_cast<uint8_t>(std::lround((nx * 0.5f + 0.5f) * 255.0f));
            pixels[offset + 1] = 128;
            pixels[offset + 2] = static_cast<uint8_t>(std::lround((nz * 0.5f + 0.5f) * 255.0f));
            pixels[offset + 3] = 255;
        }
    }
    return pixels;
}

TEST(LightingAndNormalMapping, ShaderCompilationAndPointLightAttenuation)
{
    {
        ShaderCompiler compiler;
        ASSERT_TRUE(compiler.Initialize());
        const ShaderCompileResult vs =
            compiler.CompileFile(AETHER_PBR_SHADER_PATH, "VSMain", "vs_6_0");
        const ShaderCompileResult ps =
            compiler.CompileFile(AETHER_PBR_SHADER_PATH, "PSMain", "ps_6_0");
        ASSERT_TRUE(vs.Success) << vs.Diagnostics;
        ASSERT_TRUE(ps.Success) << ps.Diagnostics;
    }

    LightingHarness harness;
    ASSERT_TRUE(harness.Initialize());

    PBRMaterial material;
    ASSERT_TRUE(material.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, MakePBRDesc(), MakeParams()));

    constexpr uint32_t kSize = 128;
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), kSize, kSize);
    ASSERT_TRUE(probe.IsValid());

    // Point light 2 units in front of the plane center, aiming toward the camera.
    const auto red = Light::MakePoint({ 0.0f, 0.0f, -2.0f }, { 1.0f, 0.0f, 0.0f }, 6.0f, 10.0f);
    const PixelImage nearLight = RenderPlane(harness, probe, material, { red });
    EXPECT_GT(nearLight.At(64, 64).R, 100u) << "Point light should illuminate the plane";
    EXPECT_EQ(nearLight.At(64, 64).G, 0u);
    EXPECT_EQ(nearLight.At(2, 2).R, 0u) << "Background must remain clear";

    // Doubling distance reduces radiance via windowed inverse-square falloff.
    const auto farther = Light::MakePoint({ 0.0f, 0.0f, -3.0f }, { 1.0f, 0.0f, 0.0f }, 6.0f, 10.0f);
    const PixelImage farLight = RenderPlane(harness, probe, material, { farther });
    EXPECT_GT(nearLight.At(64, 64).R, farLight.At(64, 64).R + 30u)
        << "Point light must attenuate with distance";

    // Halving intensity reduces brightness.
    const auto halfIntensity = Light::MakePoint({ 0.0f, 0.0f, -2.0f }, { 1.0f, 0.0f, 0.0f }, 3.0f, 10.0f);
    const PixelImage dimLight = RenderPlane(harness, probe, material, { halfIntensity });
    EXPECT_GT(nearLight.At(64, 64).R, dimLight.At(64, 64).R + 20u)
        << "Point light intensity must scale radiance";

    // Range shorter than the light distance produces zero contribution.
    const auto outOfRange = Light::MakePoint({ 0.0f, 0.0f, -2.0f }, { 1.0f, 0.0f, 0.0f }, 6.0f, 1.5f);
    const PixelImage rangeClipped = RenderPlane(harness, probe, material, { outOfRange });
    EXPECT_EQ(rangeClipped.At(64, 64).R, 0u)
        << "Point light outside its range must not affect the surface";

    // White light tints with albedo (all channels equal for neutral albedo).
    const auto white = Light::MakePoint({ 0.0f, 0.0f, -2.0f }, { 1.0f, 1.0f, 1.0f }, 6.0f, 10.0f);
    const PixelImage whiteLight = RenderPlane(harness, probe, material, { white });
    EXPECT_NEAR(whiteLight.At(64, 64).R, whiteLight.At(64, 64).G, 3u);
    EXPECT_NEAR(whiteLight.At(64, 64).G, whiteLight.At(64, 64).B, 3u);

    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);
    material.Shutdown();
    harness.Shutdown();
}

TEST(LightingAndNormalMapping, SpotLightConeDirectionAndFalloff)
{
    LightingHarness harness;
    ASSERT_TRUE(harness.Initialize());

    PBRMaterial material;
    ASSERT_TRUE(material.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, MakePBRDesc(), MakeParams()));

    constexpr uint32_t kSize = 128;
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), kSize, kSize);

    const auto narrow = Light::MakeSpot(
        { 0.0f, 0.0f, -2.0f }, { 0.0f, 0.0f, 1.0f },
        { 1.0f, 1.0f, 1.0f }, 10.0f, 10.0f, 10.0f, 15.0f);
    const PixelImage narrowImage = RenderPlane(harness, probe, material, { narrow });
    EXPECT_GT(narrowImage.At(64, 64).R, 100u)
        << "Surface on the spot axis should be lit";
    EXPECT_LT(narrowImage.At(96, 64).R, 10u)
        << "Surface outside the narrow cone should be dark";

    const auto wide = Light::MakeSpot(
        { 0.0f, 0.0f, -2.0f }, { 0.0f, 0.0f, 1.0f },
        { 1.0f, 1.0f, 1.0f }, 10.0f, 10.0f, 15.0f, 35.0f);
    const PixelImage wideImage = RenderPlane(harness, probe, material, { wide });
    EXPECT_GT(wideImage.At(96, 64).R, narrowImage.At(96, 64).R + 30u)
        << "A wider cone should illuminate off-axis surfaces";

    // Rotating the cone away from the plane extinguishes the center.
    const auto aimedAway = Light::MakeSpot(
        { 0.0f, 0.0f, -2.0f }, { 1.0f, 0.0f, 0.0f },
        { 1.0f, 1.0f, 1.0f }, 10.0f, 10.0f, 15.0f, 35.0f);
    const PixelImage awayImage = RenderPlane(harness, probe, material, { aimedAway });
    EXPECT_EQ(awayImage.At(64, 64).R, 0u)
        << "Surface behind the spot cone must not be lit";

    // Range clipping also applies to spot lights.
    const auto shortRange = Light::MakeSpot(
        { 0.0f, 0.0f, -2.0f }, { 0.0f, 0.0f, 1.0f },
        { 1.0f, 1.0f, 1.0f }, 10.0f, 1.5f, 15.0f, 35.0f);
    const PixelImage clippedImage = RenderPlane(harness, probe, material, { shortRange });
    EXPECT_EQ(clippedImage.At(64, 64).R, 0u);

    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);
    material.Shutdown();
    harness.Shutdown();
}

TEST(LightingAndNormalMapping, MultipleLightsAndExtraDirectionalCombine)
{
    LightingHarness harness;
    ASSERT_TRUE(harness.Initialize());

    PBRMaterial material;
    ASSERT_TRUE(material.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, MakePBRDesc(), MakeParams()));

    constexpr uint32_t kSize = 128;
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), kSize, kSize);

    const auto red = Light::MakePoint({ -0.8f, 0.0f, -2.0f }, { 1.0f, 0.0f, 0.0f }, 6.0f, 8.0f);
    const auto green = Light::MakePoint({ 0.8f, 0.0f, -2.0f }, { 0.0f, 1.0f, 0.0f }, 6.0f, 8.0f);
    const PixelImage combined = RenderPlane(harness, probe, material, { red, green });
    const Pixel center = combined.At(64, 64);
    EXPECT_GT(center.R, 40u) << "Red point light should contribute at center";
    EXPECT_GT(center.G, 40u) << "Green point light should contribute at center";
    EXPECT_LT(center.B, 5u);
    EXPECT_GT(combined.At(32, 64).R, combined.At(32, 64).G + 20u)
        << "Left side should be dominated by the red light";
    EXPECT_GT(combined.At(96, 64).G, combined.At(96, 64).R + 20u)
        << "Right side should be dominated by the green light";

    // Extra directional lights are also supported in the local light array.
    const auto extraDirectional = Light::MakeDirectional(
        { 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 1.0f }, 1.5f);
    const PixelImage dirOnly = RenderPlane(harness, probe, material, { extraDirectional });
    EXPECT_GT(dirOnly.At(64, 64).B, 80u)
        << "Extra directional light in the light array should work";
    EXPECT_NEAR(dirOnly.At(64, 64).R, 0u, 2u);

    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);
    material.Shutdown();
    harness.Shutdown();
}

TEST(LightingAndNormalMapping, NormalMapPerturbsSurfaceAndHonorsStrength)
{
    LightingHarness harness;
    ASSERT_TRUE(harness.Initialize());

    auto uploadFence = harness.Device->CreateFence();
    ASSERT_NE(uploadFence, nullptr);

    const std::vector<uint8_t> flatPixels = MakeConstantNormalMap(64, 0.0f, 0.0f);
    const std::vector<uint8_t> slantedPixels = MakeConstantNormalMap(64, 0.70f, 0.0f);
    const std::vector<uint8_t> ridgedPixels = MakeRidgedNormalMap(64);

    Texture2D flatTexture;
    Texture2D slantedTexture;
    Texture2D ridgedTexture;
    ASSERT_TRUE(flatTexture.Initialize(
        *harness.Device, *harness.Context.GetQueue(), *uploadFence,
        64, 64, flatPixels.data(), flatPixels.size(), "FlatNormalMap"));
    ASSERT_TRUE(slantedTexture.Initialize(
        *harness.Device, *harness.Context.GetQueue(), *uploadFence,
        64, 64, slantedPixels.data(), slantedPixels.size(), "SlantedNormalMap"));
    ASSERT_TRUE(ridgedTexture.Initialize(
        *harness.Device, *harness.Context.GetQueue(), *uploadFence,
        64, 64, ridgedPixels.data(), ridgedPixels.size(), "RidgedNormalMap"));

    PBRMaterial noMap;
    PBRMaterial flatMap;
    PBRMaterial slantedMap;
    PBRMaterial zeroStrength;
    PBRMaterial ridgedMap;
    ASSERT_TRUE(noMap.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, MakePBRDesc(), MakeParams()));
    ASSERT_TRUE(flatMap.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, MakePBRDesc(&flatTexture), MakeParams()));
    PBRMaterialParams slantedParams = MakeParams();
    slantedParams.NormalStrength = 1.0f;
    ASSERT_TRUE(slantedMap.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, MakePBRDesc(&slantedTexture), slantedParams));
    slantedParams.NormalStrength = 0.0f;
    ASSERT_TRUE(zeroStrength.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, MakePBRDesc(&slantedTexture), slantedParams));
    ASSERT_TRUE(ridgedMap.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, MakePBRDesc(&ridgedTexture), MakeParams()));

    constexpr uint32_t kSize = 128;
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), kSize, kSize);

    // Light placed to the left: a normal tilted toward +X must darken the
    // surface, proving the tangent-space X axis maps to world +X.
    const auto leftLight = Light::MakePoint(
        { -1.5f, 0.0f, -2.0f }, { 1.0f, 1.0f, 1.0f }, 10.0f, 10.0f);
    const PixelImage baseImage = RenderPlane(harness, probe, noMap, { leftLight });
    const PixelImage flatImage = RenderPlane(harness, probe, flatMap, { leftLight });
    const PixelImage slantedImage = RenderPlane(harness, probe, slantedMap, { leftLight });
    const PixelImage zeroImage = RenderPlane(harness, probe, zeroStrength, { leftLight });

    EXPECT_LE(MaxChannelDifference(baseImage, flatImage), 2u)
        << "A flat normal map must match the unperturbed geometric normal up to 8-bit quantization";
    EXPECT_GT(baseImage.At(64, 64).R, slantedImage.At(64, 64).R + 25u)
        << "Normal map tilted toward +X must darken a light from the left";
    EXPECT_LE(MaxChannelDifference(baseImage, zeroImage), 2u)
        << "NormalStrength=0 must disable normal perturbation";

    // A UV-varying normal map must produce spatially varying shading.
    const auto frontLight = Light::MakePoint(
        { 0.0f, 0.0f, -2.5f }, { 1.0f, 1.0f, 1.0f }, 8.0f, 10.0f);
    const PixelImage flatFront = RenderPlane(harness, probe, flatMap, { frontLight });
    const PixelImage ridgedFront = RenderPlane(harness, probe, ridgedMap, { frontLight });
    EXPECT_GT(CountDifferentPixels(flatFront, ridgedFront), 1500u)
        << "UV-driven ridged normal map must visibly modulate shading";

    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    ridgedMap.Shutdown();
    zeroStrength.Shutdown();
    slantedMap.Shutdown();
    flatMap.Shutdown();
    noMap.Shutdown();
    ridgedTexture.Shutdown();
    slantedTexture.Shutdown();
    flatTexture.Shutdown();
    harness.Shutdown();
}

TEST(LightingAndNormalMapping, OnScreenFramesAndResizeStayClean)
{
    LightingHarness harness;
    ASSERT_TRUE(harness.Initialize());

    auto uploadFence = harness.Device->CreateFence();
    ASSERT_NE(uploadFence, nullptr);
    const std::vector<uint8_t> ridgedPixels = MakeRidgedNormalMap(64);
    Texture2D normalTexture;
    ASSERT_TRUE(normalTexture.Initialize(
        *harness.Device, *harness.Context.GetQueue(), *uploadFence,
        64, 64, ridgedPixels.data(), ridgedPixels.size(), "OnScreenNormalMap"));

    PBRMaterial material;
    PBRMaterialParams params = MakeParams();
    ASSERT_TRUE(material.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, MakePBRDesc(&normalTexture), params));

    const Camera camera = MakePlaneCamera();
    const std::vector<Light> lights = {
        Light::MakePoint({ -1.5f, 1.0f, -2.5f }, { 1.0f, 0.3f, 0.2f }, 10.0f, 12.0f),
        Light::MakeSpot({ 1.5f, -1.0f, -3.0f }, { -0.4f, 0.3f, 1.0f },
                        { 0.2f, 0.6f, 1.0f }, 16.0f, 12.0f, 20.0f, 45.0f)
    };
    constexpr float clearColor[4] = { 0.05f, 0.07f, 0.11f, 1.0f };
    const RenderItem item = MakePlaneItem(harness.Stage5Renderer.GetPlaneMesh(), material);

    for (int i = 0; i < 4; ++i)
    {
        harness.Stage5Renderer.RenderFrame(
            camera, { item }, clearColor, { 0.0f, 0.0f, 1.0f, 0.0f },
            { 0.0f, 0.0f, 0.0f, 0.0f }, { 0.02f, 0.02f, 0.02f, 0.0f }, lights);
    }
    ASSERT_TRUE(harness.Context.Resize(960, 540));
    for (int i = 0; i < 4; ++i)
    {
        harness.Stage5Renderer.RenderFrame(
            camera, { item }, clearColor, { 0.0f, 0.0f, 1.0f, 0.0f },
            { 0.0f, 0.0f, 0.0f, 0.0f }, { 0.02f, 0.02f, 0.02f, 0.0f }, lights);
    }
    harness.Context.WaitForGPU();
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    material.Shutdown();
    normalTexture.Shutdown();
    harness.Shutdown();
}

} // namespace
