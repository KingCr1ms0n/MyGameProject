#include <gtest/gtest.h>

#include <cstdint>
#include <memory>

#include "Core/Math/MathUtils.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/Camera.h"
#include "Renderer/Scene/ManorScene.h"
#include "Renderer/Texture/EnvironmentMap.h"
#include "RenderProbe.h"

namespace
{

using namespace Aether;
using namespace Aether::Math;
using namespace Aether::RHI;
using namespace Aether::Renderer;
using namespace Aether::Test;

constexpr float kClearColor[4] = { 0.04f, 0.06f, 0.10f, 1.0f };

struct ManorHarness
{
    Win32Window Window;
    std::unique_ptr<RHIDevice> Device;
    RHIContext Context;
    Aether::Renderer::Renderer EngineRenderer;
    EnvironmentMap Sky;
    ManorScene Manor;
    std::unique_ptr<RenderProbe> Probe;
    Camera ViewCamera;
    ManorFrameData Frame;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Manor Scene Test", 256, 256))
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
        auto uploadFence = Device->CreateFence();
        EnvironmentMap::SkyParams skyParams{};
        skyParams.SunDirection = { 0.35f, 0.45f, 0.82f };
        const std::vector<uint16_t> skyPixels =
            EnvironmentMap::CreateProceduralSky(128, skyParams);
        if (!uploadFence || !Sky.Initialize(*Device, *Context.GetQueue(), *uploadFence,
                128, skyPixels.data(), skyPixels.size(), "ManorTestSky") ||
            !EngineRenderer.SetEnvironmentMap(&Sky))
        {
            return false;
        }
        if (!Manor.Initialize(*Device, *Context.GetQueue(), *uploadFence,
                EngineRenderer, RHIFormat::R8G8B8A8_UNORM))
        {
            return false;
        }

        Manor.BuildFrame(Frame);
        EXPECT_EQ(Frame.Items.size(), kManorMaterialSlotCount);
        ViewCamera.Position = Frame.SuggestedCameraPosition;
        ViewCamera.LookAt(Frame.SuggestedCameraTarget);
        ViewCamera.FovY = DegreesToRadians(75.0f);
        ViewCamera.SetAspect(1.0f);

        Probe = std::make_unique<RenderProbe>(
            *Device, *Context.GetQueue(), 256, 256, kClearColor);
        return Probe && Probe->IsValid();
    }

    PixelImage RenderWithConfig(const Stage7Config& config)
    {
        EngineRenderer.SetStage7Config(config);
        EngineRenderer.RenderFrameToTarget(
            Probe->Target(), ViewCamera, Frame.Items, kClearColor,
            Frame.LightDirection, Frame.LightColor, Frame.AmbientLight, Frame.LocalLights);
        return Probe->ReadPixels(Context.GetFrameCount());
    }

    void Shutdown()
    {
        Probe.reset();
        EngineRenderer.Shutdown();
        Manor.Shutdown();
        Sky.Shutdown();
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

TEST(ManorSceneTest, DeferredHDRRendersProceduralManorDeterministically)
{
    ManorHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();
    EXPECT_GT(harness.Manor.GetTriangleCount(), 500u);
    EXPECT_EQ(harness.Manor.GetMaterialCount(), kManorMaterialSlotCount);

    Stage7Config config;
    config.DeferredEnabled = true;
    config.HDREnabled = true;
    config.SSAOEnabled = true;
    config.BloomEnabled = true;
    config.ToneMappingEnabled = true;
    config.ToneMappingMode = 1;
    config.TAAEnabled = true;
    harness.EngineRenderer.SetStage7Config(config);
    harness.EngineRenderer.RenderFrameToTarget(
        harness.Probe->Target(), harness.ViewCamera, harness.Frame.Items, kClearColor,
        harness.Frame.LightDirection, harness.Frame.LightColor,
        harness.Frame.AmbientLight, harness.Frame.LocalLights);
    harness.EngineRenderer.RenderFrameToTarget(
        harness.Probe->Target(), harness.ViewCamera, harness.Frame.Items, kClearColor,
        harness.Frame.LightDirection, harness.Frame.LightColor,
        harness.Frame.AmbientLight, harness.Frame.LocalLights);
    const PixelImage image = harness.Probe->ReadPixels(harness.Context.GetFrameCount());

    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    EXPECT_GT(harness.EngineRenderer.GetModernPipeline().GetRenderGraph().GetPassCount(), 0u);
    EXPECT_GT(CountNonClear(image), 10000u);

    uint32_t brightWarm = 0;
    for (uint32_t y = 0; y < image.Height(); ++y)
    {
        for (uint32_t x = 0; x < image.Width(); ++x)
        {
            const Pixel p = image.At(x, y);
            if (p.R > 110 && p.R >= p.B) ++brightWarm;
        }
    }
    EXPECT_GT(brightWarm, 200u);

    harness.Shutdown();
}

TEST(ManorSceneTest, LegacyForwardAndForwardHDRPathsRenderCleanly)
{
    ManorHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const uint32_t debugErrorsBefore = harness.Context.GetDebugErrorCount();

    Stage7Config legacy;
    legacy.DeferredEnabled = false;
    legacy.HDREnabled = false;
    EXPECT_GT(CountNonClear(harness.RenderWithConfig(legacy)), 10000u);

    Stage7Config forwardHDR;
    forwardHDR.DeferredEnabled = false;
    forwardHDR.HDREnabled = true;
    forwardHDR.ToneMappingEnabled = true;
    forwardHDR.ToneMappingMode = 1;
    forwardHDR.BloomEnabled = true;
    EXPECT_GT(CountNonClear(harness.RenderWithConfig(forwardHDR)), 10000u);

    EXPECT_EQ(harness.Context.GetDebugErrorCount(), debugErrorsBefore);
    harness.Shutdown();
}

} // namespace
