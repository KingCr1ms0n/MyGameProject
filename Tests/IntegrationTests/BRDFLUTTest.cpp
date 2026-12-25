#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "Core/Logging/Log.h"
#include "Core/Math/Vector2.h"
#include "Core/Math/Vector3.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Material/PBRMaterial.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Texture/EnvironmentMap.h"
#include "RenderProbe.h"

namespace
{

using namespace Aether;
using namespace Aether::Math;
using namespace Aether::RHI;
using namespace Aether::Renderer;
using namespace Aether::Test;

struct BRDFHarness
{
    Win32Window Window;
    std::unique_ptr<RHIDevice> Device;
    RHIContext Context;
    Aether::Renderer::Renderer Stage5Renderer;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine BRDF LUT Test", 1280, 720))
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

float HalfToFloat(uint16_t bits)
{
    const uint32_t sign = static_cast<uint32_t>(bits & 0x8000u) << 16;
    uint32_t exponent = (bits >> 10) & 0x1Fu;
    uint32_t mantissa = bits & 0x03FFu;
    uint32_t result = 0;
    if (exponent == 0u)
    {
        if (mantissa == 0u)
        {
            result = sign;
        }
        else
        {
            exponent = 1u;
            while ((mantissa & 0x0400u) == 0u)
            {
                mantissa <<= 1u;
                --exponent;
            }
            mantissa &= 0x03FFu;
            result = sign | ((exponent + 127u - 15u) << 23) | (mantissa << 13);
        }
    }
    else if (exponent == 31u)
    {
        result = sign | 0x7F800000u | (mantissa << 13);
    }
    else
    {
        result = sign | ((exponent + 127u - 15u) << 23) | (mantissa << 13);
    }
    float value = 0.0f;
    std::memcpy(&value, &result, sizeof(value));
    return value;
}

struct LUTSample
{
    float Scale = 0.0f;
    float Bias = 0.0f;
};

// Reads back the R16G16B16A16_FLOAT BRDF LUT through the GPU copy path.
std::vector<LUTSample> ReadBRDFLUT(BRDFHarness& harness)
{
    const BRDFLUT& lut = harness.Stage5Renderer.GetBRDFLUT();
    const uint32_t size = BRDFLUT::kSize;
    const uint32_t rowPitch = (size * 8u + 255u) & ~255u;

    RHIBufferDesc readbackDesc{};
    readbackDesc.SizeInBytes = static_cast<uint64_t>(rowPitch) * size;
    readbackDesc.Usage = RHIBufferUsage::CopyDest | RHIBufferUsage::Readback;
    readbackDesc.CPUAccessible = true;
    auto readback = harness.Device->CreateBuffer(readbackDesc);
    auto fence = harness.Device->CreateFence();
    if (!readback || !fence)
    {
        return {};
    }

    auto commandList = harness.Device->CreateCommandList(RHICommandQueueType::Direct);
    if (!commandList || !commandList->Reset())
    {
        return {};
    }
    auto& texture = const_cast<BRDFLUT&>(lut).GetTexture();
    commandList->TransitionBarrier(
        texture, RHIResourceState::ShaderResource, RHIResourceState::CopySource);
    commandList->CopyTextureToBuffer(texture, *readback, 0, 0, size, size);
    commandList->TransitionBarrier(
        texture, RHIResourceState::CopySource, RHIResourceState::ShaderResource);
    if (!commandList->Close())
    {
        return {};
    }

    const uint64_t fenceValue = fence->GetCompletedValue() + 1;
    harness.Context.GetQueue()->Execute(*commandList);
    harness.Context.GetQueue()->Signal(*fence, fenceValue);
    if (!fence->Wait(fenceValue))
    {
        return {};
    }

    const auto* bytes = static_cast<const uint8_t*>(readback->Map());
    if (!bytes)
    {
        return {};
    }
    std::vector<LUTSample> samples(static_cast<std::size_t>(size) * size);
    for (uint32_t y = 0; y < size; ++y)
    {
        for (uint32_t x = 0; x < size; ++x)
        {
            const std::size_t offset = static_cast<std::size_t>(y) * rowPitch + x * 8u;
            uint16_t scaleBits = 0;
            uint16_t biasBits = 0;
            std::memcpy(&scaleBits, bytes + offset, sizeof(scaleBits));
            std::memcpy(&biasBits, bytes + offset + 2, sizeof(biasBits));
            samples[static_cast<std::size_t>(y) * size + x] = {
                HalfToFloat(scaleBits), HalfToFloat(biasBits)
            };
        }
    }
    readback->Unmap();
    return samples;
}

LUTSample At(const std::vector<LUTSample>& samples, uint32_t x, uint32_t y)
{
    return samples[static_cast<std::size_t>(y) * BRDFLUT::kSize + x];
}

float RadicalInverse(uint32_t bits)
{
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return static_cast<float>(bits) * 2.3283064365386963e-10f;
}

// Exact CPU counterpart of BRDFLUT.hlsl (same Hammersley/GGX/Smith formulas).
LUTSample ReferenceIntegrateBRDF(float NoV, float roughness)
{
    NoV = std::clamp(NoV, 0.001f, 1.0f);
    roughness = std::clamp(roughness, 0.045f, 1.0f);
    const float vx = std::sqrt(std::max(0.0f, 1.0f - NoV * NoV));
    const float vz = NoV;
    const float alpha = roughness * roughness;
    const float alpha2 = alpha * alpha;
    const float k = alpha * 0.5f;
    const float g1v = NoV / std::max(NoV * (1.0f - k) + k, 1e-5f);

    constexpr uint32_t kSamples = BRDFLUT::kSampleCount;
    float scale = 0.0f;
    float bias = 0.0f;
    for (uint32_t i = 0u; i < kSamples; ++i)
    {
        const Vector2 xi = {
            static_cast<float>(i) / static_cast<float>(kSamples),
            RadicalInverse(i)
        };
        const float phi = 2.0f * Aether::Math::kPi * xi.X;
        const float cosTheta = std::sqrt(
            (1.0f - xi.Y) / std::max(1.0f + (alpha2 - 1.0f) * xi.Y, 1e-5f));
        const float sinTheta = std::sqrt(std::max(0.0f, 1.0f - cosTheta * cosTheta));
        const Vector3 H = {
            sinTheta * std::cos(phi), sinTheta * std::sin(phi), cosTheta
        };
        const float rawVdotH = vx * H.X + vz * H.Z;
        const Vector3 L = {
            2.0f * rawVdotH * H.X - vx,
            2.0f * rawVdotH * H.Y,
            2.0f * rawVdotH * H.Z - vz
        };
        const float NdotL = std::clamp(L.Z, 0.0f, 1.0f);
        const float NdotH = std::clamp(H.Z, 0.0f, 1.0f);
        const float VdotH = std::clamp(rawVdotH, 0.0f, 1.0f);
        if (NdotL > 0.0f)
        {
            const float g1l = NdotL / std::max(NdotL * (1.0f - k) + k, 1e-5f);
            const float G = g1v * g1l;
            const float GVis = (G * VdotH) / std::max(NdotH * NoV, 1e-5f);
            const float Fc = std::pow(1.0f - VdotH, 5.0f);
            scale += (1.0f - Fc) * GVis;
            bias += Fc * GVis;
        }
    }
    return { scale / static_cast<float>(kSamples), bias / static_cast<float>(kSamples) };
}

std::vector<uint16_t> MakeUniformCube(uint32_t faceSize, float brightness)
{
    std::vector<uint16_t> faces(static_cast<std::size_t>(6) * faceSize * faceSize * 4);
    const uint16_t value = EnvironmentMap::FloatToHalf(brightness);
    const uint16_t one = EnvironmentMap::FloatToHalf(1.0f);
    for (std::size_t i = 0; i < faces.size() / 4; ++i)
    {
        faces[i * 4 + 0] = value;
        faces[i * 4 + 1] = value;
        faces[i * 4 + 2] = value;
        faces[i * 4 + 3] = one;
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
    BRDFHarness& harness, RenderProbe& probe, const PBRMaterial& material)
{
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
    return probe.ReadPixels(harness.Context.GetFrameCount());
}

TEST(BRDFLUT, MatchesCPUSplitSumReference)
{
    BRDFHarness harness;
    ASSERT_TRUE(harness.Initialize());
    ASSERT_TRUE(harness.Stage5Renderer.GetBRDFLUT().IsInitialized());
    ASSERT_TRUE(harness.Stage5Renderer.GetBRDFLUT().HasGenerated());

    const std::vector<LUTSample> samples = ReadBRDFLUT(harness);
    ASSERT_EQ(samples.size(),
        static_cast<std::size_t>(BRDFLUT::kSize) * BRDFLUT::kSize);

    const uint32_t columns[] = { 13u, 64u, 128u, 192u, 243u };
    const uint32_t rows[] = { 26u, 64u, 128u, 192u, 243u };
    for (uint32_t y : rows)
    {
        for (uint32_t x : columns)
        {
            const float NoV = (static_cast<float>(x) + 0.5f) / BRDFLUT::kSize;
            const float roughness = (static_cast<float>(y) + 0.5f) / BRDFLUT::kSize;
            const LUTSample reference = ReferenceIntegrateBRDF(NoV, roughness);
            const LUTSample gpu = At(samples, x, y);
            EXPECT_NEAR(gpu.Scale, reference.Scale, 0.02f)
                << "Scale mismatch at NoV=" << NoV << " roughness=" << roughness;
            EXPECT_NEAR(gpu.Bias, reference.Bias, 0.02f)
                << "Bias mismatch at NoV=" << NoV << " roughness=" << roughness;
        }
    }

    // Fresnel at grazing angles shifts weight from scale to bias.
    const LUTSample grazing = At(samples, 13u, 128u);
    const LUTSample headOn = At(samples, 243u, 128u);
    EXPECT_GT(headOn.Scale, grazing.Scale + 0.10f);
    EXPECT_GT(grazing.Bias, headOn.Bias + 0.10f);

    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);
    harness.Shutdown();
}

TEST(BRDFLUT, PBRSpecularUsesLUTAndCanToggleAnalyticFallback)
{
    BRDFHarness harness;
    ASSERT_TRUE(harness.Initialize());
    auto uploadFence = harness.Device->CreateFence();
    ASSERT_NE(uploadFence, nullptr);

    const auto faces = MakeUniformCube(32, 0.8f);
    EnvironmentMap environment;
    ASSERT_TRUE(environment.Initialize(
        *harness.Device, *harness.Context.GetQueue(), *uploadFence,
        32, faces.data(), faces.size(), "BRDFLUTUniformCube"));
    ASSERT_TRUE(harness.Stage5Renderer.SetEnvironmentMap(&environment));

    PBRMaterial material;
    PBRMaterialDesc materialDesc{};
    materialDesc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
    materialDesc.DepthStencilFormat = RHIFormat::D32_FLOAT;
    PBRMaterialParams params;
    params.BaseColor = Vector4::One();
    params.Metallic = 1.0f;
    params.Roughness = 0.35f;
    ASSERT_TRUE(material.Initialize(
        *harness.Device, harness.Stage5Renderer.GetShaderCompiler(),
        AETHER_PBR_SHADER_PATH, materialDesc, params));

    RenderProbe probe(*harness.Device, *harness.Context.GetQueue(), 128, 128);
    ASSERT_TRUE(probe.IsValid());

    ASSERT_TRUE(harness.Stage5Renderer.IsUsingBRDFLUT());
    harness.Stage5Renderer.SetUseBRDFLUT(true);
    const PixelImage withLUT = RenderSphere(harness, probe, material);

    harness.Stage5Renderer.SetUseBRDFLUT(false);
    const PixelImage analytic = RenderSphere(harness, probe, material);

    EXPECT_GT(withLUT.At(64, 64).R, 40u)
        << "Metallic sphere must reflect the uniform HDR environment";
    EXPECT_GT(analytic.At(64, 64).R, 40u);
    EXPECT_GT(std::abs(static_cast<int>(withLUT.At(64, 64).R) -
                       static_cast<int>(analytic.At(64, 64).R)), 2u)
        << "The precomputed LUT must produce a distinct specular response "
           "from the analytic approximation";
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    harness.Stage5Renderer.SetUseBRDFLUT(true);
    material.Shutdown();
    harness.Stage5Renderer.SetEnvironmentMap(nullptr);
    environment.Shutdown();
    harness.Shutdown();
}

TEST(BRDFLUT, ProceduralSkyScreenFramesAndResizeStayClean)
{
    BRDFHarness harness;
    ASSERT_TRUE(harness.Initialize());
    auto uploadFence = harness.Device->CreateFence();
    ASSERT_NE(uploadFence, nullptr);

    const auto sky = EnvironmentMap::CreateProceduralSky(64);
    EnvironmentMap environment;
    ASSERT_TRUE(environment.Initialize(
        *harness.Device, *harness.Context.GetQueue(), *uploadFence,
        64, sky.data(), sky.size(), "BRDFLUTProceduralSky"));
    ASSERT_TRUE(harness.Stage5Renderer.SetEnvironmentMap(&environment));

    PBRMaterial material;
    PBRMaterialDesc materialDesc{};
    materialDesc.ColorTargetFormat = harness.Context.GetSwapChain()->GetFormat();
    materialDesc.DepthStencilFormat = RHIFormat::D32_FLOAT;
    PBRMaterialParams params;
    params.BaseColor = { 0.90f, 0.72f, 0.30f, 1.0f };
    params.Metallic = 1.0f;
    params.Roughness = 0.25f;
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
