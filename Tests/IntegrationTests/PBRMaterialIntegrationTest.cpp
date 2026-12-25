#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

#include "Core/Logging/Log.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/Transform.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "RenderProbe.h"

namespace
{

using namespace Aether;
using namespace Aether::Math;
using namespace Aether::RHI;
using namespace Aether::Renderer;
using namespace Aether::Test;

struct PBRHarness
{
    Win32Window Window;
    std::unique_ptr<RHIDevice> Device;
    RHIContext Context;
    Aether::Renderer::Renderer Stage5Renderer;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Stage 5 PBR Test", 1280, 720))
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

PBRMaterialDesc MakePBRDesc()
{
    PBRMaterialDesc desc{};
    desc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
    desc.DepthStencilFormat = RHIFormat::D32_FLOAT;
    return desc;
}

Camera MakeFrontCamera()
{
    Camera camera;
    camera.Position = { 0.0f, 0.0f, -3.0f };
    camera.SetAspect(1.0f);
    camera.LookAt(Vector3::Zero());
    return camera;
}

RenderItem MakeSphereItem(const Mesh& sphere, const PBRMaterial& material)
{
    RenderItem item;
    item.Mesh = &sphere;
    item.PBR = &material;
    item.Model = Matrix4x4::Identity();
    item.NormalMatrix = Matrix4x4::Identity();
    return item;
}

uint32_t MaxChannel(const PixelImage& image)
{
    uint32_t best = 0;
    for (uint32_t y = 0; y < image.Height(); ++y)
    {
        for (uint32_t x = 0; x < image.Width(); ++x)
        {
            const Pixel p = image.At(x, y);
            best = std::max<uint32_t>(
                best, std::max<uint32_t>(p.R, std::max<uint32_t>(p.G, p.B)));
        }
    }
    return best;
}

TEST(PBRMaterialIntegration, ShaderCompilationAndRoughnessSpecular)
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
        EXPECT_GT(vs.Bytecode.size(), 100u);
        EXPECT_GT(ps.Bytecode.size(), 100u);
    }

    PBRHarness harness;
    ASSERT_TRUE(harness.Initialize());

    PBRMaterialParams params;
    params.BaseColor = { 0.8f, 0.8f, 0.8f, 1.0f };
    params.Metallic = 0.0f;
    params.Roughness = 0.15f;

    PBRMaterial smooth;
    ASSERT_TRUE(smooth.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, MakePBRDesc(), params));
    EXPECT_FLOAT_EQ(smooth.GetParameters().Roughness, 0.15f);

    PBRMaterial rough;
    params.Roughness = 0.95f;
    ASSERT_TRUE(rough.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, MakePBRDesc(), params));

    constexpr uint32_t kSize = 128;
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), kSize, kSize);
    ASSERT_TRUE(probe.IsValid());

    const Camera camera = MakeFrontCamera();
    const Mesh& sphere = harness.Stage5Renderer.GetSphereMesh();
    const Vector4 lightDirection{ -0.45f, -0.55f, 0.70f, 0.0f };
    const Vector4 lightColor{ 1.0f, 1.0f, 1.0f, 0.0f };
    const Vector4 ambient{ 0.02f, 0.02f, 0.02f, 0.0f };
    constexpr float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, { MakeSphereItem(sphere, smooth) },
        clearColor, lightDirection, lightColor, ambient);
    const PixelImage smoothImage = probe.ReadPixels(harness.Context.GetFrameCount());

    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, { MakeSphereItem(sphere, rough) },
        clearColor, lightDirection, lightColor, ambient);
    const PixelImage roughImage = probe.ReadPixels(harness.Context.GetFrameCount());

    const uint32_t smoothPeak = MaxChannel(smoothImage);
    const uint32_t roughPeak = MaxChannel(roughImage);
    EXPECT_GT(smoothPeak, 200u) << "Low roughness should produce a bright specular highlight";
    EXPECT_GT(smoothPeak, roughPeak + 80u)
        << "Smooth dielectric must have a much stronger specular peak than rough dielectric";

    // Away from the highlight, diffuse response should be nearly identical.
    const Pixel smoothCenter = smoothImage.At(64, 64);
    const Pixel roughCenter = roughImage.At(64, 64);
    EXPECT_NEAR(smoothCenter.R, roughCenter.R, 12)
        << "Roughness should not significantly change diffuse-only center brightness";
    EXPECT_EQ(smoothImage.At(2, 2).R, 0) << "Background must remain clear";
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    smooth.Shutdown();
    rough.Shutdown();
    harness.Shutdown();
}

TEST(PBRMaterialIntegration, MetallicKillsDiffuseAndTintsSpecular)
{
    PBRHarness harness;
    ASSERT_TRUE(harness.Initialize());

    constexpr uint32_t kSize = 128;
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), kSize, kSize);
    ASSERT_TRUE(probe.IsValid());

    const Camera camera = MakeFrontCamera();
    const Mesh& sphere = harness.Stage5Renderer.GetSphereMesh();
    constexpr float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    const Vector4 noDirectLight{ 0.0f, 0.0f, 0.0f, 0.0f };
    const Vector4 ambient{ 0.5f, 0.5f, 0.5f, 0.0f };
    const Vector4 lightDirection{ -0.45f, -0.55f, 0.70f, 0.0f };

    PBRMaterialParams params;
    params.BaseColor = { 0.8f, 0.2f, 0.2f, 1.0f };
    params.Roughness = 0.4f;

    PBRMaterial dielectric;
    params.Metallic = 0.0f;
    ASSERT_TRUE(dielectric.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, MakePBRDesc(), params));

    PBRMaterial metal;
    params.Metallic = 1.0f;
    ASSERT_TRUE(metal.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, MakePBRDesc(), params));

    // Ambient-only lighting: dielectric shows diffuse, pure metal has no diffuse.
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, { MakeSphereItem(sphere, dielectric) },
        clearColor, lightDirection, noDirectLight, ambient);
    const PixelImage dielectricImage = probe.ReadPixels(harness.Context.GetFrameCount());

    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, { MakeSphereItem(sphere, metal) },
        clearColor, lightDirection, noDirectLight, ambient);
    const PixelImage metalImage = probe.ReadPixels(harness.Context.GetFrameCount());

    EXPECT_GT(dielectricImage.At(64, 64).R, 80u) << "Dielectric must receive diffuse ambient";
    EXPECT_LT(MaxChannel(metalImage), 5u)
        << "Pure metal has no diffuse response until IBL is implemented";

    // With direct light, metallic specular reflects the albedo tint (red > blue).
    const Vector4 lightColor{ 1.0f, 1.0f, 1.0f, 0.0f };
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, { MakeSphereItem(sphere, metal) },
        clearColor, lightDirection, lightColor, noDirectLight);
    const PixelImage litMetal = probe.ReadPixels(harness.Context.GetFrameCount());
    const Pixel highlight = litMetal.At(82, 42);
    EXPECT_GT(highlight.R, highlight.B + 20u)
        << "Metallic specular should be tinted by the red albedo";

    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    dielectric.Shutdown();
    metal.Shutdown();
    harness.Shutdown();
}

TEST(PBRMaterialIntegration, LightDirectionIntensityAOEmissiveAndMixedBatch)
{
    PBRHarness harness;
    ASSERT_TRUE(harness.Initialize());

    constexpr uint32_t kSize = 128;
    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), kSize, kSize);
    ASSERT_TRUE(probe.IsValid());

    const Camera camera = MakeFrontCamera();
    const Mesh& sphere = harness.Stage5Renderer.GetSphereMesh();
    constexpr float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    const Vector4 noLight{ 0.0f, 0.0f, 0.0f, 0.0f };
    const Vector4 noAmbient{ 0.0f, 0.0f, 0.0f, 0.0f };
    const Vector4 fullLight{ 1.0f, 1.0f, 1.0f, 0.0f };
    const Vector4 halfLight{ 0.5f, 0.5f, 0.5f, 0.0f };
    const Vector4 frontLight{ 0.0f, 0.0f, 1.0f, 0.0f }; // travels +Z
    const Vector4 backLight{ 0.0f, 0.0f, -1.0f, 0.0f }; // travels -Z

    PBRMaterialParams params;
    params.BaseColor = { 0.8f, 0.8f, 0.8f, 1.0f };
    params.Roughness = 0.6f;

    PBRMaterial mat;
    ASSERT_TRUE(mat.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, MakePBRDesc(), params));

    // Light direction: front-lit vs back-lit.
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, { MakeSphereItem(sphere, mat) },
        clearColor, frontLight, fullLight, noAmbient);
    const PixelImage frontLit = probe.ReadPixels(harness.Context.GetFrameCount());
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, { MakeSphereItem(sphere, mat) },
        clearColor, backLight, fullLight, noAmbient);
    const PixelImage backLit = probe.ReadPixels(harness.Context.GetFrameCount());
    EXPECT_GT(frontLit.At(64, 64).R, backLit.At(64, 64).R + 40u)
        << "Front-facing surface must be brighter when light comes from the camera side";

    // Light intensity: 0.5 vs 1.0 scales linear radiance before output clamping.
    const Vector4 halfIntensity{ 0.5f, 0.5f, 0.5f, 0.0f };
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, { MakeSphereItem(sphere, mat) },
        clearColor, frontLight, halfIntensity, noAmbient);
    const PixelImage halfLit = probe.ReadPixels(harness.Context.GetFrameCount());
    EXPECT_GT(frontLit.At(64, 64).R, halfLit.At(64, 64).R + 20u)
        << "Doubling light intensity must increase surface brightness";

    // Ambient occlusion scales the diffuse ambient contribution.
    const Vector4 ambient{ 0.5f, 0.5f, 0.5f, 0.0f };
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, { MakeSphereItem(sphere, mat) },
        clearColor, frontLight, noLight, ambient);
    const PixelImage aoOne = probe.ReadPixels(harness.Context.GetFrameCount());

    params.AmbientOcclusion = 0.2f;
    ASSERT_TRUE(mat.SetParameters(params));
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, { MakeSphereItem(sphere, mat) },
        clearColor, frontLight, noLight, ambient);
    const PixelImage aoLow = probe.ReadPixels(harness.Context.GetFrameCount());
    EXPECT_GT(aoOne.At(64, 64).R, aoLow.At(64, 64).R + 40u)
        << "Lower ambient occlusion must darken indirect diffuse response";

    // Emissive contributes even with all lights disabled.
    params.AmbientOcclusion = 1.0f;
    params.EmissiveColor = { 0.0f, 1.0f, 0.0f, 0.0f };
    params.EmissiveIntensity = 0.8f;
    ASSERT_TRUE(mat.SetParameters(params));
    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, { MakeSphereItem(sphere, mat) },
        clearColor, frontLight, noLight, noAmbient);
    const PixelImage emissive = probe.ReadPixels(harness.Context.GetFrameCount());
    EXPECT_GT(emissive.At(64, 64).G, 170u);
    EXPECT_LT(emissive.At(64, 64).R, 15u);

    // Mixed Basic + PBR draw batch in the same frame with correct material bindings.
    BasicMaterial basic;
    BasicMaterialDesc basicDesc{};
    basicDesc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
    basicDesc.DepthStencilFormat = RHIFormat::D32_FLOAT;
    ASSERT_TRUE(basic.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_BASIC_SHADER_PATH, basicDesc));

    params.EmissiveIntensity = 0.0f;
    params.BaseColor = { 0.0f, 0.0f, 1.0f, 1.0f };
    params.Metallic = 0.0f;
    params.Roughness = 0.5f;
    ASSERT_TRUE(mat.SetParameters(params));

    Transform leftTransform;
    leftTransform.Position = { -1.1f, 0.0f, 0.0f };
    Transform rightTransform;
    rightTransform.Position = { 1.1f, 0.0f, 0.0f };

    RenderItem leftItem;
    leftItem.Mesh = &sphere;
    leftItem.Material = &basic;
    leftItem.Model = leftTransform.GetWorldMatrix();
    leftItem.NormalMatrix = leftTransform.GetNormalMatrix();
    leftItem.BaseColor = { 1.0f, 0.0f, 0.0f, 1.0f };

    RenderItem rightItem = MakeSphereItem(sphere, mat);
    rightItem.Model = rightTransform.GetWorldMatrix();
    rightItem.NormalMatrix = rightTransform.GetNormalMatrix();

    harness.Stage5Renderer.RenderFrameToTarget(
        probe.Target(), camera, { leftItem, rightItem },
        clearColor, frontLight, fullLight, noAmbient);
    const PixelImage mixed = probe.ReadPixels(harness.Context.GetFrameCount());
    EXPECT_GT(mixed.At(20, 64).R, 100u) << "Basic material sphere should be red";
    EXPECT_LT(mixed.At(20, 64).B, 30u);
    EXPECT_GT(mixed.At(110, 64).B, 50u) << "PBR material sphere should be blue";
    EXPECT_LT(mixed.At(110, 64).R, 30u);

    // On-screen frames + resize must stay free of debug layer errors.
    constexpr float stageClear[4] = { 0.05f, 0.07f, 0.11f, 1.0f };
    for (int i = 0; i < 4; ++i)
    {
        harness.Stage5Renderer.RenderFrame(
            camera, { leftItem, rightItem }, stageClear, frontLight);
    }
    ASSERT_TRUE(harness.Context.Resize(960, 540));
    for (int i = 0; i < 4; ++i)
    {
        harness.Stage5Renderer.RenderFrame(
            camera, { leftItem, rightItem }, stageClear, frontLight);
    }
    harness.Context.WaitForGPU();
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    basic.Shutdown();
    mat.Shutdown();
    harness.Shutdown();
}

} // namespace
