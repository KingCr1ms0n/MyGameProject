#include <gtest/gtest.h>

#include <d3d12.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "AtmosphereGoldenScene.h"
#include "Core/Imaging/ImageDiff.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "Resource/Import/ImageCodec.h"
#include "Renderer/Texture/VirtualTexture.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "RHI/RHITypes.h"

namespace
{

using Aether::Renderer::VirtualTextureConfig;
using Aether::Renderer::VirtualTextureConstants;
using Aether::Renderer::VirtualTextureDeviceCaps;
using Aether::Renderer::VirtualTextureRenderer;
using Aether::Renderer::VirtualTextureRenderConfig;
using Aether::Renderer::VirtualTextureUploadRequest;

constexpr uint32_t kWidth = 256u;
constexpr uint32_t kHeight = 256u;
constexpr uint32_t kRowPitch = 1024u; // (256 * 4 + 255) & ~255

std::string FullscreenShaderPath()
{
#ifdef AETHER_FULLSCREEN_SHADER_PATH
    return AETHER_FULLSCREEN_SHADER_PATH;
#else
    return "Shaders/Fullscreen.hlsl";
#endif
}

std::string SampleShaderPath()
{
#ifdef AETHER_VIRTUAL_TEXTURE_SHADER_PATH
    return AETHER_VIRTUAL_TEXTURE_SHADER_PATH;
#else
    return "Shaders/VirtualTexture.hlsl";
#endif
}

std::string FeedbackShaderPath()
{
#ifdef AETHER_VIRTUAL_TEXTURE_FEEDBACK_SHADER_PATH
    return AETHER_VIRTUAL_TEXTURE_FEEDBACK_SHADER_PATH;
#else
    return "Shaders/VirtualTextureFeedback.hlsl";
#endif
}

VirtualTextureConfig SmallConfig()
{
    VirtualTextureConfig config{};
    config.RootPageCount = 2u;
    config.MipCount = 3u;
    config.PageSize = 32u;
    config.PhysicalPageCount = 8u;
    config.MaxLoadsPerFrame = 4u;
    config.MaxEvictionsPerFrame = 4u;
    config.FeedbackWidth = 32u;
    config.FeedbackHeight = 32u;
    return config;
}

std::vector<uint8_t> MakePageTile(const VirtualTextureUploadRequest& request)
{
    const VirtualTextureConfig config = SmallConfig();
    std::vector<uint8_t> tile(
        static_cast<std::size_t>(config.PageSize) * config.PageSize * 4u, 0u);
    const uint8_t red = static_cast<uint8_t>(
        48u + ((request.Key.X * 47u + request.Key.Y * 61u +
                request.Key.MipLevel * 73u) & 0x7Fu));
    const uint8_t green = static_cast<uint8_t>(
        32u + ((request.Key.X * 23u + request.Key.Y * 97u +
                request.PhysicalSlot * 31u) & 0x7Fu));
    const uint8_t blue = static_cast<uint8_t>(
        64u + ((request.Key.Y * 29u + request.Key.MipLevel * 41u +
                request.PhysicalSlot * 17u) & 0x7Fu));
    for (std::size_t i = 0; i < tile.size(); i += 4u)
    {
        tile[i + 0u] = red;
        tile[i + 1u] = green;
        tile[i + 2u] = blue;
        tile[i + 3u] = 255u;
    }
    return tile;
}

bool DeterministicTileProvider(
    const VirtualTextureUploadRequest& request, std::vector<uint8_t>& tile)
{
    tile = MakePageTile(request);
    return true;
}

struct VirtualTextureHarness
{
    Aether::Win32Window Window;
    std::unique_ptr<Aether::RHI::RHIDevice> Device;
    std::unique_ptr<Aether::RHI::RHICommandQueue> Queue;
    std::unique_ptr<Aether::RHI::RHIFence> Fence;
    Aether::Renderer::ShaderCompiler Compiler;
    VirtualTextureRenderer VT;
    std::unique_ptr<Aether::RHI::RHITexture> RenderTarget;
    std::unique_ptr<Aether::RHI::RHIDescriptorHeap> RtvHeap;
    Aether::RHI::RHIDescriptorHandle Rtv;
    std::unique_ptr<Aether::RHI::RHIBuffer> Readback;

    bool Initialize(
        const VirtualTextureRenderConfig& config,
        const VirtualTextureDeviceCaps& caps,
        bool vtOptIn,
        bool vrsOptIn,
        bool forceSoftwareFeedback = true)
    {
        if (!Window.Initialize(L"AetherEngine Virtual Texture Probe", kWidth, kHeight))
        {
            return false;
        }
        Device = Aether::RHI::RHICreateDevice(Aether::RHI::RHIBackend::D3D12);
        Queue = Device ? Device->CreateCommandQueue(
            Aether::RHI::RHICommandQueueType::Direct) : nullptr;
        Fence = Device ? Device->CreateFence() : nullptr;
        if (!Device || !Queue || !Fence || !Compiler.Initialize())
        {
            return false;
        }

        VirtualTextureRenderConfig adjusted = config;
        adjusted.ForceSoftwareFeedback = forceSoftwareFeedback;
        if (!VT.Initialize(*Device, Compiler, adjusted, caps, vtOptIn, vrsOptIn,
                FullscreenShaderPath(), SampleShaderPath(),
                FeedbackShaderPath()))
        {
            return false;
        }

        Aether::RHI::RHITextureDesc colorDesc{};
        colorDesc.Width = kWidth;
        colorDesc.Height = kHeight;
        colorDesc.Format = Aether::RHI::RHIFormat::R8G8B8A8_UNORM;
        colorDesc.Usage = Aether::RHI::RHITextureUsage::RenderTarget;
        colorDesc.InitialState = Aether::RHI::RHIResourceState::RenderTarget;
        colorDesc.ClearColor = std::array<float, 4>{ 0.05f, 0.05f, 0.05f, 1.0f };
        RenderTarget = Device->CreateTexture(colorDesc);

        Aether::RHI::RHIDescriptorHeapDesc rtvDesc{};
        rtvDesc.Type = Aether::RHI::RHIDescriptorHeapType::RTV;
        rtvDesc.Capacity = 1u;
        RtvHeap = Device->CreateDescriptorHeap(rtvDesc);
        if (!RenderTarget || !RtvHeap)
        {
            return false;
        }
        Rtv = RtvHeap->CreateRenderTargetView(*RenderTarget, 0u);

        Aether::RHI::RHIBufferDesc readbackDesc{};
        readbackDesc.SizeInBytes = static_cast<uint64_t>(kRowPitch) * kHeight;
        readbackDesc.Usage = Aether::RHI::RHIBufferUsage::Readback |
                             Aether::RHI::RHIBufferUsage::CopyDest;
        readbackDesc.CPUAccessible = true;
        Readback = Device->CreateBuffer(readbackDesc);
        return Rtv.Valid && Readback != nullptr;
    }

    void Shutdown()
    {
        VT.Shutdown();
        Readback.reset();
        Rtv = {};
        RtvHeap.reset();
        RenderTarget.reset();
        Compiler.Shutdown();
        Fence.reset();
        Queue.reset();
        if (Device) Device->Shutdown();
        Device.reset();
        Window.Shutdown();
    }

    std::vector<uint8_t> ReadPixels()
    {
        auto list = Device->CreateCommandList(Aether::RHI::RHICommandQueueType::Direct);
        if (!list || !list->Reset())
        {
            return {};
        }
        list->TransitionBarrier(*RenderTarget,
            Aether::RHI::RHIResourceState::RenderTarget,
            Aether::RHI::RHIResourceState::CopySource);
        list->CopyTextureToBuffer(*RenderTarget, *Readback, 0u, 0u, kWidth, kHeight);
        list->TransitionBarrier(*RenderTarget,
            Aether::RHI::RHIResourceState::CopySource,
            Aether::RHI::RHIResourceState::RenderTarget);
        if (!list->Close())
        {
            return {};
        }
        const uint64_t fenceValue = Fence->GetCompletedValue() + 1u;
        Queue->Execute(*list);
        Queue->Signal(*Fence, fenceValue);
        if (!Fence->Wait(fenceValue))
        {
            return {};
        }
        const auto* bytes = static_cast<const uint8_t*>(Readback->Map());
        if (!bytes)
        {
            return {};
        }
        std::vector<uint8_t> rgba(static_cast<std::size_t>(kWidth) * kHeight * 4u);
        for (uint32_t row = 0; row < kHeight; ++row)
        {
            std::memcpy(rgba.data() + static_cast<std::size_t>(row) * kWidth * 4u,
                        bytes + static_cast<std::size_t>(row) * kRowPitch,
                        kWidth * 4u);
        }
        Readback->Unmap();
        return rgba;
    }
};

TEST(Stage12VirtualTextureRender, ActivePathResolvesFeedbackAndProducesDeterministicPixels)
{
    VirtualTextureRenderConfig config{};
    config.Residency = SmallConfig();
    VirtualTextureDeviceCaps caps{};
    caps.VrsTier = D3D12_VARIABLE_SHADING_RATE_TIER_1;
    caps.SamplerFeedbackTier = D3D12_SAMPLER_FEEDBACK_TIER_0_9;
    caps.HardwareSamplerFeedbackAvailable = true;

    VirtualTextureHarness harness;
    ASSERT_TRUE(harness.Initialize(config, caps, true, true, true));
    EXPECT_TRUE(harness.VT.IsActive());
    EXPECT_TRUE(harness.VT.IsVrsActive());
    EXPECT_FALSE(harness.VT.UsesHardwareSamplerFeedback());

    constexpr float clearColor[4] = { 0.05f, 0.05f, 0.05f, 1.0f };
    for (uint32_t frame = 0; frame < 5u; ++frame)
    {
        const VirtualTextureConstants constants =
            VirtualTextureConstants::MakeDefault(config.Residency, true);
        ASSERT_TRUE(harness.VT.RenderFrame(*harness.Queue, *harness.Fence,
            harness.Rtv, kWidth, kHeight, constants, DeterministicTileProvider));
    }

    const auto pixels = harness.ReadPixels();
    ASSERT_EQ(pixels.size(), static_cast<std::size_t>(kWidth) * kHeight * 4u);
    std::set<uint32_t> sampledColors;
    for (uint32_t y = 16u; y < kHeight; y += 32u)
    {
        for (uint32_t x = 16u; x < kWidth; x += 32u)
        {
            const std::size_t offset =
                (static_cast<std::size_t>(y) * kWidth + x) * 4u;
            const uint32_t rgb = static_cast<uint32_t>(pixels[offset]) |
                                 (static_cast<uint32_t>(pixels[offset + 1u]) << 8) |
                                 (static_cast<uint32_t>(pixels[offset + 2u]) << 16);
            sampledColors.insert(rgb);
        }
    }
    EXPECT_GT(sampledColors.size(), 1u)
        << "Virtual texture page sampling is uniform";
    EXPECT_GT(harness.VT.GetSystem().GetStats().ResidentPages, 0u);
    EXPECT_GT(harness.VT.GetSystem().GetStats().FeedbackRawEntries, 0u);
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);
    harness.Shutdown();
}

TEST(Stage12VirtualTextureRender, UnsupportedDeviceFallsBackSilentlyToOrdinarySampling)
{
    VirtualTextureRenderConfig config{};
    config.Residency = SmallConfig();
    VirtualTextureDeviceCaps caps{}; // no VRS, no hardware sampler feedback

    // Without hardware feedback or VRS, VT still runs on the portable software
    // feedback buffer while VRS and hardware feedback silently fall back.
    VirtualTextureHarness softwareFeedback;
    ASSERT_TRUE(softwareFeedback.Initialize(config, caps, true, true, true));
    EXPECT_TRUE(softwareFeedback.VT.IsActive());
    EXPECT_FALSE(softwareFeedback.VT.IsVrsActive());
    EXPECT_FALSE(softwareFeedback.VT.UsesHardwareSamplerFeedback());
    const VirtualTextureConstants vtConstants =
        VirtualTextureConstants::MakeDefault(config.Residency, true);
    ASSERT_TRUE(softwareFeedback.VT.RenderFrame(*softwareFeedback.Queue,
        *softwareFeedback.Fence, softwareFeedback.Rtv, kWidth, kHeight,
        vtConstants, DeterministicTileProvider));
    EXPECT_EQ(softwareFeedback.Device->GetDebugErrorCount(), 0u);
    softwareFeedback.Shutdown();

    // An invalid/unsupported VT configuration degrades to ordinary sampling
    // with pixel-identical output and zero debug layer errors.
    VirtualTextureRenderConfig brokenConfig = config;
    brokenConfig.Residency.PageSize = 100u; // non power-of-two
    VirtualTextureHarness degraded;
    ASSERT_TRUE(degraded.Initialize(brokenConfig, caps, true, true, true));
    EXPECT_FALSE(degraded.VT.IsActive());
    EXPECT_FALSE(degraded.VT.IsVrsActive());
    EXPECT_EQ(degraded.VT.GetSystem().GetStats().FallbackReason,
              Aether::Renderer::VirtualTextureFallbackReason::InvalidConfig);

    const VirtualTextureConstants fallbackConstants =
        VirtualTextureConstants::MakeDefault(config.Residency, false);
    const VirtualTextureRenderer::TileProvider failingProvider =
        [](const VirtualTextureUploadRequest&, std::vector<uint8_t>&) { return false; };
    ASSERT_TRUE(degraded.VT.RenderFrame(*degraded.Queue, *degraded.Fence,
        degraded.Rtv, kWidth, kHeight, fallbackConstants, failingProvider));
    const auto fallbackPixels = degraded.ReadPixels();
    ASSERT_EQ(fallbackPixels.size(),
              static_cast<std::size_t>(kWidth) * kHeight * 4u);
    EXPECT_EQ(degraded.Device->GetDebugErrorCount(), 0u);

    VirtualTextureHarness optOut;
    ASSERT_TRUE(optOut.Initialize(config, caps, false, false, true));
    EXPECT_FALSE(optOut.VT.IsActive());
    ASSERT_TRUE(optOut.VT.RenderFrame(*optOut.Queue, *optOut.Fence, optOut.Rtv,
        kWidth, kHeight, fallbackConstants, failingProvider));
    const auto optOutPixels = optOut.ReadPixels();
    ASSERT_EQ(optOutPixels.size(), fallbackPixels.size());
    EXPECT_EQ(fallbackPixels, optOutPixels)
        << "Degraded fallback must match ordinary sampling";

    degraded.Shutdown();
    optOut.Shutdown();
}

TEST(Stage12VirtualTextureRender, VrsAndHardwareFeedbackGateOnReportedCapabilities)
{
    VirtualTextureRenderConfig config{};
    config.Residency = SmallConfig();
    VirtualTextureConstants constants =
        VirtualTextureConstants::MakeDefault(config.Residency, true);

    VirtualTextureDeviceCaps tier2Caps{};
    tier2Caps.VrsTier = D3D12_VARIABLE_SHADING_RATE_TIER_2;
    tier2Caps.SamplerFeedbackTier = D3D12_SAMPLER_FEEDBACK_TIER_1_0;
    tier2Caps.HardwareSamplerFeedbackAvailable = true;
    VirtualTextureHarness tier2;
    ASSERT_TRUE(tier2.Initialize(config, tier2Caps, true, true, false));
    EXPECT_TRUE(tier2.VT.IsActive());
    EXPECT_TRUE(tier2.VT.IsVrsActive());
    EXPECT_TRUE(tier2.VT.UsesHardwareSamplerFeedback());
    ASSERT_TRUE(tier2.VT.RenderFrame(*tier2.Queue, *tier2.Fence, tier2.Rtv,
        kWidth, kHeight, constants, DeterministicTileProvider));
    EXPECT_EQ(tier2.Device->GetDebugErrorCount(), 0u);
    tier2.Shutdown();

    VirtualTextureDeviceCaps vrsOnlyCaps{};
    vrsOnlyCaps.VrsTier = D3D12_VARIABLE_SHADING_RATE_TIER_1;
    VirtualTextureHarness vrsOnly;
    ASSERT_TRUE(vrsOnly.Initialize(config, vrsOnlyCaps, true, true, false));
    EXPECT_TRUE(vrsOnly.VT.IsActive());
    EXPECT_TRUE(vrsOnly.VT.IsVrsActive());
    EXPECT_FALSE(vrsOnly.VT.UsesHardwareSamplerFeedback());
    ASSERT_TRUE(vrsOnly.VT.RenderFrame(*vrsOnly.Queue, *vrsOnly.Fence, vrsOnly.Rtv,
        kWidth, kHeight, constants, DeterministicTileProvider));
    EXPECT_EQ(vrsOnly.Device->GetDebugErrorCount(), 0u);
    vrsOnly.Shutdown();
}

TEST(Stage12VirtualTextureRender, VirtualTextureSceneMatchesGoldenImage)
{
    std::vector<uint8_t> rgba;
    uint32_t debugErrors = 0u;
    ASSERT_TRUE(Aether::Test::AtmosphereGoldenScene::RenderVirtualTexture(
        rgba, &debugErrors));
    ASSERT_EQ(debugErrors, 0u);
    ASSERT_EQ(rgba.size(),
        static_cast<std::size_t>(Aether::Test::AtmosphereGoldenScene::kWidth) *
        Aether::Test::AtmosphereGoldenScene::kHeight * 4u);

    const std::filesystem::path baselinePath =
        std::filesystem::path(AETHER_BASELINE_DIR) / "VirtualTextureGolden.png";
    const Aether::Resource::Rgba8Image baseline =
        Aether::Resource::LoadPngRGBA8(baselinePath);
    ASSERT_TRUE(baseline.Valid()) << baselinePath.string();
    ASSERT_EQ(baseline.Width, Aether::Test::AtmosphereGoldenScene::kWidth);
    ASSERT_EQ(baseline.Height, Aether::Test::AtmosphereGoldenScene::kHeight);

    const Aether::Imaging::ImageDiffTolerance tolerance{};
    const Aether::Imaging::ImageDiffMetrics metrics = Aether::Imaging::ComputeImageDiff(
        rgba.data(), baseline.Width * 4u, baseline.Pixels.data(),
        baseline.Width * 4u, baseline.Width, baseline.Height);
    EXPECT_TRUE(Aether::Imaging::IsWithinTolerance(metrics, tolerance))
        << Aether::Imaging::FormatImageDiff(metrics, tolerance);
}

TEST(Stage12VirtualTextureRender, DetectsVirtualTextureRegressions)
{
    const std::filesystem::path baselinePath =
        std::filesystem::path(AETHER_BASELINE_DIR) / "VirtualTextureGolden.png";
    const Aether::Resource::Rgba8Image baseline =
        Aether::Resource::LoadPngRGBA8(baselinePath);
    ASSERT_TRUE(baseline.Valid()) << baselinePath.string();

    const auto measure = [&](bool vtEnabled, bool vrsEnabled, uint32_t tileSeed)
    {
        std::vector<uint8_t> rgba;
        uint32_t debugErrors = 0u;
        EXPECT_TRUE(Aether::Test::AtmosphereGoldenScene::RenderVirtualTexture(
            rgba, &debugErrors, vtEnabled, vrsEnabled, tileSeed));
        EXPECT_EQ(debugErrors, 0u);
        return Aether::Imaging::ComputeImageDiff(
            rgba.data(), baseline.Width * 4u, baseline.Pixels.data(),
            baseline.Width * 4u, baseline.Width, baseline.Height);
    };

    // Perturbation 1: disable VT sampling (fallback path).
    EXPECT_GT(measure(false, true, 0u).MeanAbsoluteError, 1.0f);
    // Perturbation 2: change deterministic tile provider contents.
    EXPECT_GT(measure(true, true, 3u).MeanAbsoluteError, 1.0f);
}

} // namespace
