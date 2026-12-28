#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <vector>

#include "Core/Imaging/ImageDiff.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/PostProcess/FullscreenPass.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "Renderer/Water/WaterRenderer.h"
#include "Resource/Import/ImageCodec.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITypes.h"
#include "World/Terrain/ITerrainQuery.h"
#include "World/Water/WaterSystem.h"

namespace
{

using Aether::Math::Matrix4x4;
using Aether::Math::Vector3;
using Aether::Math::Vector4;
using Aether::Renderer::FullscreenPass;
using Aether::Renderer::FullscreenPassDesc;
using Aether::Renderer::ShaderCompiler;
using Aether::Renderer::WaterConstants;
using Aether::Renderer::WaterRenderer;
using Aether::RHI::RHIFormat;
using Aether::RHI::RHIResourceState;
using Aether::World::ITerrainQuery;
using Aether::World::WaterConfig;
using Aether::World::WaterSystem;

constexpr uint32_t kWidth = 320;
constexpr uint32_t kHeight = 240;
constexpr uint32_t kRowPitch = 1280; // (320 * 4 + 255) & ~255

const std::filesystem::path GoldenPath()
{
#ifdef AETHER_BASELINE_DIR
    return std::filesystem::path(AETHER_BASELINE_DIR) / "WaterGolden.png";
#else
    return std::filesystem::path("Tests/Baselines/WaterGolden.png");
#endif
}

class BasinTerrain final : public ITerrainQuery
{
public:
    float HeightAt(float x, float z) const noexcept override
    {
        const float dx = (x - 128.0f) / 48.0f;
        const float dz = (z - 128.0f) / 48.0f;
        return -4.0f + 5.0f * (dx * dx + dz * dz);
    }
    Vector3 NormalAt(float x, float z) const noexcept override
    {
        const float step = 0.25f;
        const float dhdx = (HeightAt(x + step, z) - HeightAt(x - step, z)) / (2.0f * step);
        const float dhdz = (HeightAt(x, z + step) - HeightAt(x, z - step)) / (2.0f * step);
        return Vector3{ -dhdx, 1.0f, -dhdz }.Normalize();
    }
    uint32_t LayerAt(float, float, float* outWeights, uint32_t maxLayers) const noexcept override
    {
        const uint32_t count = std::min(4u, maxLayers);
        if (outWeights)
        {
            for (uint32_t i = 0; i < count; ++i) outWeights[i] = 1.0f / count;
        }
        return count;
    }
    bool HasTerrain() const noexcept override { return true; }
};

struct WaterHarness
{
    Aether::Win32Window Window;
    std::unique_ptr<Aether::RHI::RHIDevice> Device;
    std::unique_ptr<Aether::RHI::RHICommandQueue> Queue;
    std::unique_ptr<Aether::RHI::RHIFence> Fence;
    ShaderCompiler Compiler;
    FullscreenPass BackdropPass;
    FullscreenPass WaterCopyPass;
    WaterRenderer Surface;
    std::unique_ptr<Aether::RHI::RHITexture> BackdropRT;
    std::unique_ptr<Aether::RHI::RHITexture> WaterRT;
    std::unique_ptr<Aether::RHI::RHITexture> DepthTarget;
    std::unique_ptr<Aether::RHI::RHIDescriptorHeap> RtvHeap;
    std::unique_ptr<Aether::RHI::RHIDescriptorHeap> DsvHeap;
    std::unique_ptr<Aether::RHI::RHIDescriptorHeap> SrvHeap;
    Aether::RHI::RHIDescriptorHandle BackdropRtv;
    Aether::RHI::RHIDescriptorHandle WaterRtv;
    Aether::RHI::RHIDescriptorHandle Dsv;
    std::unique_ptr<Aether::RHI::RHIBuffer> DummyCB;
    std::unique_ptr<Aether::RHI::RHIBuffer> Readback;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Water Regression", kWidth, kHeight))
        {
            return false;
        }
        Device = Aether::RHI::RHICreateDevice(Aether::RHI::RHIBackend::D3D12);
        if (!Device) return false;
        Queue = Device->CreateCommandQueue(Aether::RHI::RHICommandQueueType::Direct);
        Fence = Device->CreateFence();
        if (!Queue || !Fence) return false;
        if (!Compiler.Initialize()) return false;

        FullscreenPassDesc backdropDesc{};
        backdropDesc.Name = "WaterBackdrop";
        backdropDesc.ShaderFilePath = AETHER_WATER_BACKDROP_SHADER_PATH;
        backdropDesc.EntryPoint = "PSMain";
        backdropDesc.ColorTargetFormats = { RHIFormat::R8G8B8A8_UNORM };
        backdropDesc.RootConstantBufferCount = 1;
        backdropDesc.SRVCount = 1;
        if (!BackdropPass.Initialize(*Device, Compiler,
                AETHER_FULLSCREEN_SHADER_PATH, backdropDesc))
        {
            return false;
        }

        FullscreenPassDesc copyDesc{};
        copyDesc.Name = "WaterCopy";
        copyDesc.ShaderFilePath = AETHER_WATER_SHADER_PATH;
        copyDesc.EntryPoint = "WaterCopyPS";
        copyDesc.ColorTargetFormats = { RHIFormat::R8G8B8A8_UNORM };
        copyDesc.RootConstantBufferCount = 1;
        copyDesc.SRVCount = 1;
        copyDesc.Samplers = { FullscreenPass::MakeSampler(0) };
        if (!WaterCopyPass.Initialize(*Device, Compiler,
                AETHER_FULLSCREEN_SHADER_PATH, copyDesc))
        {
            return false;
        }

        if (!Surface.Initialize(*Device, Compiler, AETHER_WATER_SHADER_PATH,
                RHIFormat::R8G8B8A8_UNORM, RHIFormat::D32_FLOAT))
        {
            return false;
        }

        Aether::RHI::RHITextureDesc colorDesc{};
        colorDesc.Width = kWidth;
        colorDesc.Height = kHeight;
        colorDesc.Format = RHIFormat::R8G8B8A8_UNORM;
        colorDesc.Usage = Aether::RHI::RHITextureUsage::RenderTarget |
                          Aether::RHI::RHITextureUsage::ShaderResource;
        colorDesc.InitialState = RHIResourceState::RenderTarget;
        colorDesc.ClearColor = std::array<float, 4>{ 0.1f, 0.2f, 0.3f, 1.0f };
        BackdropRT = Device->CreateTexture(colorDesc);
        colorDesc.Usage = Aether::RHI::RHITextureUsage::RenderTarget;
        WaterRT = Device->CreateTexture(colorDesc);
        if (!BackdropRT || !WaterRT) return false;

        Aether::RHI::RHITextureDesc depthDesc{};
        depthDesc.Width = kWidth;
        depthDesc.Height = kHeight;
        depthDesc.Format = RHIFormat::D32_FLOAT;
        depthDesc.Usage = Aether::RHI::RHITextureUsage::DepthStencil;
        depthDesc.InitialState = RHIResourceState::DepthWrite;
        DepthTarget = Device->CreateTexture(depthDesc);
        if (!DepthTarget) return false;

        Aether::RHI::RHIDescriptorHeapDesc rtvDesc{};
        rtvDesc.Type = Aether::RHI::RHIDescriptorHeapType::RTV;
        rtvDesc.Capacity = 2;
        RtvHeap = Device->CreateDescriptorHeap(rtvDesc);
        if (!RtvHeap) return false;
        BackdropRtv = RtvHeap->CreateRenderTargetView(*BackdropRT, 0);
        WaterRtv = RtvHeap->CreateRenderTargetView(*WaterRT, 1);
        if (!BackdropRtv.Valid || !WaterRtv.Valid) return false;

        Aether::RHI::RHIDescriptorHeapDesc dsvDesc{};
        dsvDesc.Type = Aether::RHI::RHIDescriptorHeapType::DSV;
        dsvDesc.Capacity = 1;
        DsvHeap = Device->CreateDescriptorHeap(dsvDesc);
        if (!DsvHeap) return false;
        Dsv = DsvHeap->CreateDepthStencilView(*DepthTarget, 0);
        if (!Dsv.Valid) return false;

        Aether::RHI::RHIDescriptorHeapDesc srvDesc{};
        srvDesc.Type = Aether::RHI::RHIDescriptorHeapType::CBV_SRV_UAV;
        srvDesc.Capacity = 2;
        srvDesc.ShaderVisible = true;
        SrvHeap = Device->CreateDescriptorHeap(srvDesc);
        if (!SrvHeap) return false;

        Aether::RHI::RHIBufferDesc cbDesc{};
        cbDesc.SizeInBytes = 16;
        cbDesc.Usage = Aether::RHI::RHIBufferUsage::Constant;
        cbDesc.CPUAccessible = true;
        DummyCB = Device->CreateBuffer(cbDesc);
        if (!DummyCB) return false;

        Aether::RHI::RHIBufferDesc rbDesc{};
        rbDesc.SizeInBytes = static_cast<uint64_t>(kRowPitch) * kHeight;
        rbDesc.Usage = Aether::RHI::RHIBufferUsage::Readback |
                       Aether::RHI::RHIBufferUsage::CopyDest;
        rbDesc.CPUAccessible = true;
        Readback = Device->CreateBuffer(rbDesc);
        return Readback != nullptr;
    }

    void Shutdown()
    {
        Surface.Shutdown();
        WaterCopyPass.Shutdown();
        BackdropPass.Shutdown();
        Compiler.Shutdown();
        Readback.reset();
        DummyCB.reset();
        SrvHeap.reset();
        Dsv = {};
        DsvHeap.reset();
        WaterRtv = {};
        BackdropRtv = {};
        RtvHeap.reset();
        DepthTarget.reset();
        WaterRT.reset();
        BackdropRT.reset();
        Fence.reset();
        Queue.reset();
        if (Device) Device->Shutdown();
        Device.reset();
        Window.Shutdown();
    }

    std::vector<uint8_t> Render(const WaterConstants& constants)
    {
        Surface.SetConstants(0, constants);
        if (!SrvHeap->CreateShaderResourceView(*BackdropRT, 0).Valid ||
            !SrvHeap->CreateShaderResourceView(*BackdropRT, 1).Valid)
        {
            return {};
        }

        auto list = Device->CreateCommandList(Aether::RHI::RHICommandQueueType::Direct);
        if (!list || !list->Reset()) return {};
        constexpr float clearColor[4] = { 0.1f, 0.2f, 0.3f, 1.0f };
        list->SetViewport(0.0f, 0.0f, kWidth, kHeight);
        list->SetScissorRect(0, 0, kWidth, kHeight);

        // Pass 1: spatially varying backdrop used as the reflection/refraction source.
        list->SetRenderTarget(BackdropRtv);
        BackdropPass.Draw(*list, { DummyCB.get() }, *SrvHeap, 0);
        list->TransitionBarrier(*BackdropRT, RHIResourceState::RenderTarget,
            RHIResourceState::ShaderResource);

        // Pass 2: copy backdrop into the water target, then composite the water mesh.
        list->SetRenderTarget(WaterRtv, Dsv);
        list->ClearDepthStencil(Dsv, 1.0f);
        WaterCopyPass.Draw(*list, { DummyCB.get() }, *SrvHeap, 0);
        Surface.Draw(*list, 0, *SrvHeap, 0);
        list->TransitionBarrier(*BackdropRT, RHIResourceState::ShaderResource,
            RHIResourceState::RenderTarget);

        list->TransitionBarrier(*WaterRT, RHIResourceState::RenderTarget,
            RHIResourceState::CopySource);
        list->CopyTextureToBuffer(*WaterRT, *Readback, 0, 0, kWidth, kHeight);
        list->TransitionBarrier(*WaterRT, RHIResourceState::CopySource,
            RHIResourceState::RenderTarget);
        if (!list->Close()) return {};

        const uint64_t fenceValue = Fence->GetCompletedValue() + 1;
        Queue->Execute(*list);
        Queue->Signal(*Fence, fenceValue);
        if (!Fence->Wait(fenceValue)) return {};

        const auto* mapped = static_cast<const uint8_t*>(Readback->Map());
        if (!mapped) return {};
        std::vector<uint8_t> rgba(static_cast<std::size_t>(kWidth) * kHeight * 4u);
        for (uint32_t row = 0; row < kHeight; ++row)
        {
            std::memcpy(rgba.data() + static_cast<std::size_t>(row) * kWidth * 4u,
                mapped + static_cast<std::size_t>(row) * kRowPitch, kWidth * 4u);
        }
        Readback->Unmap();
        return rgba;
    }
};

struct WaterCase
{
    const char* Name;
    float Reflection;
    float Refraction;
    bool FoamEnabled;
    float TimeSeconds;
};

WaterConstants MakeConstants(const WaterCase& item)
{
    constexpr float sx = 2.0f / 128.0f;
    constexpr float sy = 2.0f / 128.0f;
    constexpr float sz = 1.0f / 64.0f;
    WaterConstants c{};
    // Row-vector matrix (v * M), row-major storage matching row_major HLSL:
    // translation lives in row 3, not in the last column.
    c.ViewProjection = Matrix4x4(std::array<float, 16>{
        sx, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, sz * 0.5f, 0.0f,
        0.0f, sy, 0.0f, 0.0f,
        -128.0f * sx, -128.0f * sy, 0.5f, 1.0f });
    c.CameraParams = { 128.0f, 40.0f, 128.0f, item.TimeSeconds };
    c.WaterParams = { item.Reflection, item.Refraction,
                      item.FoamEnabled ? 1.0f : 0.0f, 2.5f };
    c.ColorParams = { 0.16f, 0.52f, 0.55f, 0.85f };
    c.SunParams = { 0.5f, 0.66f, -0.56f, 1.0f };
    c.ScreenParams = { static_cast<float>(kWidth), static_cast<float>(kHeight),
                       1.0f, 1.0f };
    return c;
}

Aether::Renderer::WaterSurfaceMesh ToSurfaceMesh(
    const Aether::World::WaterMeshData& src)
{
    static_assert(sizeof(Aether::World::WaterVertex) ==
                  sizeof(Aether::Renderer::WaterSurfaceVertex),
        "World and Renderer water vertex layouts must match");
    Aether::Renderer::WaterSurfaceMesh out;
    out.Vertices.resize(src.Vertices.size());
    if (!src.Vertices.empty())
    {
        std::memcpy(out.Vertices.data(), src.Vertices.data(),
            src.Vertices.size() * sizeof(Aether::World::WaterVertex));
    }
    out.Indices = src.Indices;
    out.WaterLevel = src.WaterLevel;
    out.TimeSeconds = src.TimeSeconds;
    return out;
}

std::vector<uint8_t> RenderCase(WaterHarness& harness, const WaterCase& item)
{
    BasinTerrain terrain;
    WaterConfig config;
    config.CellSize = 32.0f;
    config.CellSegments = 8u;
    config.WaterLevel = 0.0f;
    WaterSystem system;
    system.Initialize(&terrain, config);
    for (int32_t z = 2; z < 6; ++z)
    {
        for (int32_t x = 2; x < 6; ++x)
        {
            system.ActivateCell(static_cast<uint32_t>(z * 8 + x), x, z);
        }
    }
    system.Update({ 128.0f, 40.0f, 128.0f }, item.TimeSeconds);
    EXPECT_FALSE(system.GetMesh().IsEmpty());
    EXPECT_TRUE(harness.Surface.Upload(ToSurfaceMesh(system.GetMesh())));
    return harness.Render(MakeConstants(item));
}

TEST(Stage12WaterRender, WaterSurfaceMatchesGoldenAndDetectsReflectionRefractionChanges)
{
    WaterHarness harness;
    ASSERT_TRUE(harness.Initialize());

    const WaterCase baseline = { "baseline", 0.6f, 0.55f, true, 1.25f };
    const auto goldenRgba = RenderCase(harness, baseline);
    ASSERT_EQ(goldenRgba.size(), static_cast<std::size_t>(kWidth) * kHeight * 4u);

    const auto path = GoldenPath();
    char* envValue = nullptr;
    _dupenv_s(&envValue, nullptr, "AETHER_CAPTURE_WATER_GOLDEN");
    const bool captureGolden = envValue != nullptr;
    std::free(envValue);
    if (captureGolden)
    {
        ASSERT_TRUE(Aether::Resource::SavePngRGBA8(
            path, kWidth, kHeight, goldenRgba.data()));
        std::cout << "[WaterGolden] Captured " << path.string() << std::endl;
    }
    const auto golden = Aether::Resource::LoadPngRGBA8(path);
    ASSERT_TRUE(golden.Valid()) << "Missing WaterGolden.png: " << path.string();
    const Aether::Imaging::ImageDiffTolerance tolerance;
    const auto baselineMetrics = Aether::Imaging::ComputeImageDiff(
        goldenRgba.data(), kWidth * 4u, golden.Pixels.data(), golden.Width * 4u,
        kWidth, kHeight);
    EXPECT_TRUE(Aether::Imaging::IsWithinTolerance(baselineMetrics, tolerance))
        << Aether::Imaging::FormatImageDiff(baselineMetrics, tolerance);

    const std::vector<WaterCase> perturbations = {
        { "ReflectionDisabled", 0.0f, 0.55f, true, 1.25f },
        { "RefractionDisabled", 0.6f, 0.0f, true, 1.25f },
        { "FoamDisabled", 0.6f, 0.55f, false, 1.25f },
        { "WaveTimeShifted", 0.6f, 0.55f, true, 3.75f },
    };
    for (const auto& item : perturbations)
    {
        const auto candidate = RenderCase(harness, item);
        ASSERT_EQ(candidate.size(), goldenRgba.size()) << item.Name;
        const auto metrics = Aether::Imaging::ComputeImageDiff(
            goldenRgba.data(), kWidth * 4u, candidate.data(), kWidth * 4u,
            kWidth, kHeight);
        std::cout << "[WaterProbe] " << item.Name << " -> "
                  << Aether::Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
        EXPECT_FALSE(Aether::Imaging::IsWithinTolerance(metrics, tolerance))
            << item.Name << " was not detected as a regression";
    }
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);
    harness.Shutdown();
}

} // namespace
