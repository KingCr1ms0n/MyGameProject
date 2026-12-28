#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

#include "Core/Imaging/ImageDiff.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Instancing/InstanceBatchBuilder.h"
#include "Renderer/Instancing/InstanceBuffer.h"
#include "Resource/Import/ImageCodec.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITypes.h"
#include "World/Terrain/ITerrainQuery.h"
#include "World/Vegetation/VegetationDensityMap.h"
#include "World/Vegetation/VegetationSystem.h"

namespace
{

using Aether::Math::Matrix4x4;
using Aether::Math::Vector3;
using Aether::Math::Vector4;
using Aether::Renderer::InstanceBatchBuilder;
using Aether::Renderer::InstanceBuffer;
using Aether::Renderer::InstanceBufferData;
using Aether::Renderer::Mesh;
using Aether::Renderer::MeshData;
using Aether::Renderer::Vertex;
using Aether::RHI::RHIFormat;
using Aether::RHI::RHIResourceState;
using Aether::World::ITerrainQuery;
using Aether::World::VegetationBiome;
using Aether::World::VegetationDensityMap;
using Aether::World::VegetationSpecies;
using Aether::World::VegetationSystem;
using Aether::World::VegetationSystemConfig;

constexpr uint32_t kWidth = 320;
constexpr uint32_t kHeight = 240;
constexpr uint32_t kRowPitch = 1280; // (320 * 4 + 255) & ~255

const std::filesystem::path GoldenPath()
{
#ifdef AETHER_BASELINE_DIR
    return std::filesystem::path(AETHER_BASELINE_DIR) / "VegetationGolden.png";
#else
    return std::filesystem::path("Tests/Baselines/VegetationGolden.png");
#endif
}

std::vector<uint8_t> ReadShaderBytecode(const char* path)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return {};
    const auto size = file.tellg();
    if (size <= 0) return {};
    file.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<std::size_t>(size));
    file.read(reinterpret_cast<char*>(bytes.data()), size);
    return bytes;
}

class VegetationTestTerrain final : public ITerrainQuery
{
public:
    float HeightAt(float x, float z) const noexcept override
    {
        return 2.0f * std::sin(x * 0.08f) + 1.5f * std::cos(z * 0.06f);
    }
    Vector3 NormalAt(float x, float z) const noexcept override
    {
        const float step = 0.25f;
        const float dhdx = (HeightAt(x + step, z) - HeightAt(x - step, z)) / (2.0f * step);
        const float dhdz = (HeightAt(x, z + step) - HeightAt(x, z - step)) / (2.0f * step);
        const float inv = 1.0f / std::sqrt(dhdx * dhdx + 1.0f + dhdz * dhdz);
        return { -dhdx * inv, inv, -dhdz * inv };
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

struct VegetationConstants
{
    Matrix4x4 ViewProjection;
    Vector4 SceneParams;   // x=time, y=windStrength, z=windFrequency, w=crossfadeEnabled
    Vector4 WindDirection;
    Vector4 CameraParams;
    Vector4 Tint;
};
static_assert(sizeof(VegetationConstants) == 128, "VegetationConstants layout mismatch");

struct VegetationHarness
{
    Aether::Win32Window Window;
    std::unique_ptr<Aether::RHI::RHIDevice> Device;
    std::unique_ptr<Aether::RHI::RHICommandQueue> Queue;
    std::unique_ptr<Aether::RHI::RHIFence> Fence;
    std::unique_ptr<Aether::RHI::RHIRootSignature> RootSignature;
    std::unique_ptr<Aether::RHI::RHIPipelineState> Pipeline;
    std::unique_ptr<Aether::RHI::RHITexture> RenderTarget;
    std::unique_ptr<Aether::RHI::RHITexture> DepthTarget;
    std::unique_ptr<Aether::RHI::RHIDescriptorHeap> RtvHeap;
    std::unique_ptr<Aether::RHI::RHIDescriptorHeap> DsvHeap;
    Aether::RHI::RHIDescriptorHandle Rtv;
    Aether::RHI::RHIDescriptorHandle Dsv;
    std::unique_ptr<Aether::RHI::RHIBuffer> ConstantBuffer;
    std::unique_ptr<Aether::RHI::RHIBuffer> Readback;
    std::unique_ptr<Aether::RHI::RHIDescriptorHeap> SrvHeap;
    Mesh Frond;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Vegetation Regression", kWidth, kHeight))
        {
            return false;
        }
        Device = Aether::RHI::RHICreateDevice(Aether::RHI::RHIBackend::D3D12);
        if (!Device) return false;
        Queue = Device->CreateCommandQueue(Aether::RHI::RHICommandQueueType::Direct);
        if (!Queue) return false;
        Fence = Device->CreateFence();
        if (!Fence) return false;

        const auto vs = ReadShaderBytecode(AETHER_VEGETATION_VS_PATH);
        const auto ps = ReadShaderBytecode(AETHER_VEGETATION_PS_PATH);
        if (vs.empty() || ps.empty()) return false;

        Aether::RHI::RHIRootSignatureDesc rootDesc{};
        rootDesc.RootConstantBufferCount = 1;
        Aether::RHI::RHIDescriptorTableDesc srvTable{};
        srvTable.Visibility = Aether::RHI::RHIShaderVisibility::All;
        srvTable.Ranges.push_back({ Aether::RHI::RHIDescriptorType::SRV, 0, 2, 0 });
        rootDesc.Tables.push_back(srvTable);
        RootSignature = Device->CreateRootSignature(rootDesc);
        if (!RootSignature) return false;

        Aether::RHI::RHIGraphicsPipelineDesc pipelineDesc{};
        pipelineDesc.RootSignature = RootSignature.get();
        pipelineDesc.VertexShader = { vs.data(), static_cast<uint32_t>(vs.size()) };
        pipelineDesc.PixelShader = { ps.data(), static_cast<uint32_t>(ps.size()) };
        pipelineDesc.VertexAttributes.push_back(
            { "POSITION", 0, RHIFormat::R32G32B32_FLOAT, 0, 0 });
        pipelineDesc.VertexStrideInBytes = Mesh::kVertexStrideInBytes;
        pipelineDesc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
        pipelineDesc.DepthStencilFormat = RHIFormat::D32_FLOAT;
        pipelineDesc.CullMode = Aether::RHI::RHICullMode::None;
        Pipeline = Device->CreateGraphicsPipeline(pipelineDesc);
        if (!Pipeline) return false;

        Aether::RHI::RHITextureDesc rtDesc{};
        rtDesc.Width = kWidth;
        rtDesc.Height = kHeight;
        rtDesc.Format = RHIFormat::R8G8B8A8_UNORM;
        rtDesc.Usage = Aether::RHI::RHITextureUsage::RenderTarget;
        rtDesc.InitialState = RHIResourceState::RenderTarget;
        rtDesc.ClearColor = std::array<float, 4>{ 1.0f, 0.0f, 1.0f, 1.0f };
        RenderTarget = Device->CreateTexture(rtDesc);
        if (!RenderTarget) return false;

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
        rtvDesc.Capacity = 1;
        RtvHeap = Device->CreateDescriptorHeap(rtvDesc);
        if (!RtvHeap) return false;
        Rtv = RtvHeap->CreateRenderTargetView(*RenderTarget, 0);
        if (!Rtv.Valid) return false;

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
        cbDesc.SizeInBytes = sizeof(VegetationConstants);
        cbDesc.Usage = Aether::RHI::RHIBufferUsage::Constant;
        cbDesc.CPUAccessible = true;
        ConstantBuffer = Device->CreateBuffer(cbDesc);
        if (!ConstantBuffer) return false;

        Aether::RHI::RHIBufferDesc rbDesc{};
        rbDesc.SizeInBytes = static_cast<uint64_t>(kRowPitch) * kHeight;
        rbDesc.Usage = Aether::RHI::RHIBufferUsage::Readback | Aether::RHI::RHIBufferUsage::CopyDest;
        rbDesc.CPUAccessible = true;
        Readback = Device->CreateBuffer(rbDesc);
        if (!Readback) return false;

        MeshData data;
        // A tall frond triangle in local space; height drives wind/crossfade.
        data.Vertices.push_back({ { -2.2f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, {}, {}, {} });
        data.Vertices.push_back({ { 2.2f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, {}, {}, {} });
        data.Vertices.push_back({ { 0.0f, 8.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, {}, {}, {} });
        data.Indices = { 0u, 1u, 2u };
        return Frond.Initialize(*Device, *Queue, *Fence, data);
    }

    void Shutdown()
    {
        Frond.Shutdown();
        SrvHeap.reset();
        Readback.reset();
        ConstantBuffer.reset();
        Dsv = {};
        DsvHeap.reset();
        DepthTarget.reset();
        Rtv = {};
        RtvHeap.reset();
        RenderTarget.reset();
        Pipeline.reset();
        RootSignature.reset();
        Fence.reset();
        Queue.reset();
        if (Device) Device->Shutdown();
        Device.reset();
        Window.Shutdown();
    }

    std::vector<uint8_t> Render(const VegetationSystem& system,
        const VegetationConstants& constants,
        Aether::Renderer::InstanceBuffer& instanceBuffer,
        Aether::RHI::RHIBuffer& windBuffer)
    {
        void* mapped = ConstantBuffer->Map();
        if (!mapped) return {};
        std::memcpy(mapped, &constants, sizeof(constants));
        ConstantBuffer->Unmap();

        SrvHeap->CreateStructuredBufferSRV(windBuffer, 0);
        SrvHeap->CreateStructuredBufferSRV(instanceBuffer.GetBuffer(), 1);

        auto list = Device->CreateCommandList(Aether::RHI::RHICommandQueueType::Direct);
        if (!list || !list->Reset()) return {};
        constexpr float clearColor[4] = { 1.0f, 0.0f, 1.0f, 1.0f };
        list->ClearRenderTarget(Rtv, clearColor);
        list->ClearDepthStencil(Dsv, 1.0f);
        list->SetRenderTarget(Rtv, Dsv);
        list->SetViewport(0.0f, 0.0f, kWidth, kHeight);
        list->SetScissorRect(0, 0, kWidth, kHeight);
        list->SetPipelineState(*Pipeline);
        list->SetRootSignature(*RootSignature);
        list->SetGraphicsRootConstantBuffer(0, *ConstantBuffer);
        list->SetDescriptorHeap(*SrvHeap, 0);
        list->SetGraphicsRootDescriptorTable(1, *SrvHeap, 0);
        list->SetVertexBuffer(0, Frond.GetVertexBuffer());
        list->SetIndexBuffer(Frond.GetIndexBuffer(), 0, RHIFormat::R32_UINT);
        list->DrawIndexed(Frond.GetIndexCount(), system.GetStats().InstanceCount);
        list->TransitionBarrier(*RenderTarget, RHIResourceState::RenderTarget,
            RHIResourceState::CopySource);
        list->CopyTextureToBuffer(*RenderTarget, *Readback, 0, 0, kWidth, kHeight);
        list->TransitionBarrier(*RenderTarget, RHIResourceState::CopySource,
            RHIResourceState::RenderTarget);
        if (!list->Close()) return {};

        const uint64_t fenceValue = Fence->GetCompletedValue() + 1;
        Queue->Execute(*list);
        Queue->Signal(*Fence, fenceValue);
        if (!Fence->Wait(fenceValue)) return {};

        const auto* readMapped = static_cast<const uint8_t*>(Readback->Map());
        if (!readMapped) return {};
        std::vector<uint8_t> rgba(static_cast<std::size_t>(kWidth) * kHeight * 4u);
        for (uint32_t row = 0; row < kHeight; ++row)
        {
            std::memcpy(rgba.data() + static_cast<std::size_t>(row) * kWidth * 4u,
                readMapped + static_cast<std::size_t>(row) * kRowPitch, kWidth * 4u);
        }
        Readback->Unmap();
        return rgba;
    }
};

VegetationConstants MakeConstants(bool windEnabled, bool crossfadeEnabled)
{
    constexpr float sx = 1.0f / 64.0f;
    constexpr float sy = 1.0f / 64.0f;
    constexpr float sz = 1.0f / 200.0f;
    constexpr float uy = 0.435f;
    constexpr float uz = -0.9f;
    constexpr float fy = 0.9f;
    constexpr float fz = 0.435f;
    VegetationConstants c{};
    c.ViewProjection = Matrix4x4(std::array<float, 16>{
        sx, 0.0f, 0.0f, -128.0f * sx,
        0.0f, uy * sy, uz * sy, (uy * 0.0f + uz * -128.0f) * sy,
        0.0f, fy * sz * 0.5f, fz * sz * 0.5f, (fy * 0.0f + fz * -128.0f) * sz * 0.5f + 0.5f,
        0.0f, 0.0f, 0.0f, 1.0f });
    c.SceneParams = { 1.25f, windEnabled ? 1.0f : 0.0f, 2.0f,
        crossfadeEnabled ? 1.0f : 0.0f };
    c.WindDirection = { 1.0f, 0.0f, 0.3f, 0.0f };
    c.CameraParams = { 128.0f, 40.0f, 128.0f, 1.0f };
    c.Tint = { 0.85f, 0.95f, 0.55f, 1.0f };
    return c;
}

VegetationSystemConfig MakeSystemConfig(float densityScale, bool wind, bool crossfade)
{
    VegetationSystemConfig config;
    config.CellSize = 64.0f;
    config.Scatter.AttemptsPerCell = 18;
    config.Scatter.DensityScale = densityScale;
    config.Scatter.Seed = 2026u;
    config.WindEnabled = wind;
    config.LodCrossfadeEnabled = crossfade;
    return config;
}

struct VegetationCase
{
    const char* Name;
    float DensityScale;
    bool WindEnabled;
    bool CrossfadeEnabled;
};

std::vector<uint8_t> RenderCase(VegetationHarness& harness, const VegetationCase& item)
{
    VegetationTestTerrain terrain;
    VegetationDensityMap density;
    EXPECT_TRUE(density.Initialize(9, 256.0f, VegetationBiome::Forest, 77u));

    VegetationSpecies grass;
    grass.Id = 1;
    grass.Name = "MeadowGrass";
    grass.Geometry = &harness.Frond;
    grass.Density = 0.9f;
    grass.WindStrength = 1.2f;
    grass.LodNear = 15.0f;
    grass.LodFar = 60.0f;
    VegetationSpecies shrub;
    shrub.Id = 2;
    shrub.Name = "ForestShrub";
    shrub.Geometry = &harness.Frond;
    shrub.Density = 0.7f;
    shrub.WindStrength = 0.8f;
    shrub.LodNear = 10.0f;
    shrub.LodFar = 45.0f;

    VegetationSystem system;
    system.Initialize(&terrain, &density, { grass, shrub },
        MakeSystemConfig(item.DensityScale, item.WindEnabled, item.CrossfadeEnabled));
    for (int32_t z = 0; z < 4; ++z)
    {
        for (int32_t x = 0; x < 4; ++x)
        {
            system.ActivateCell(static_cast<uint32_t>(z * 4 + x), x, z);
        }
    }
    system.Update({ 128.0f, 40.0f, 128.0f }, 1.25f);

    std::vector<Aether::Renderer::InstanceSource> sources;
    system.BuildInstanceSources(sources);
    Aether::Renderer::InstanceBatchLimits limits;
    limits.MaxInstancesPerGroup = 100000u;
    auto result = InstanceBatchBuilder::Build(sources, {}, limits);
    const auto instanceData = InstanceBatchBuilder::BuildInstanceData(result);
    const auto windData = system.BuildGpuWindData();
    EXPECT_EQ(instanceData.size(), windData.size());
    if (instanceData.empty()) return {};

    InstanceBuffer instanceBuffer;
    EXPECT_TRUE(instanceBuffer.Initialize(*harness.Device));
    EXPECT_TRUE(instanceBuffer.EnsureCapacity(static_cast<uint32_t>(instanceData.size())));
    EXPECT_TRUE(instanceBuffer.Upload(instanceData));

    Aether::RHI::RHIBufferDesc windDesc{};
    windDesc.SizeInBytes = windData.size() * sizeof(Vector4);
    windDesc.Usage = Aether::RHI::RHIBufferUsage::Structured;
    windDesc.StructureByteStride = sizeof(Vector4);
    windDesc.CPUAccessible = true;
    auto windBuffer = harness.Device->CreateBuffer(windDesc);
    if (!windBuffer) return {};
    void* windMapped = windBuffer->Map();
    if (!windMapped) return {};
    std::memcpy(windMapped, windData.data(), windDesc.SizeInBytes);
    windBuffer->Unmap();

    auto rgba = harness.Render(system, MakeConstants(item.WindEnabled, item.CrossfadeEnabled),
        instanceBuffer, *windBuffer);
    windBuffer.reset();
    instanceBuffer.Shutdown();
    return rgba;
}

TEST(Stage12VegetationRender, VegetationSceneMatchesGoldenAndDetectsPerturbations)
{
    VegetationHarness harness;
    ASSERT_TRUE(harness.Initialize());

    const VegetationCase baseline = { "baseline", 1.0f, true, true };
    const auto goldenRgba = RenderCase(harness, baseline);
    ASSERT_EQ(goldenRgba.size(), static_cast<std::size_t>(kWidth) * kHeight * 4u);

    const auto path = GoldenPath();
    char* envValue = nullptr;
    _dupenv_s(&envValue, nullptr, "AETHER_CAPTURE_VEGETATION_GOLDEN");
    const bool captureGolden = envValue != nullptr;
    std::free(envValue);
    if (captureGolden)
    {
        ASSERT_TRUE(Aether::Resource::SavePngRGBA8(
            path, kWidth, kHeight, goldenRgba.data()));
        std::cout << "[VegetationGolden] Captured " << path.string() << std::endl;
    }
    const auto golden = Aether::Resource::LoadPngRGBA8(path);
    ASSERT_TRUE(golden.Valid()) << "Missing VegetationGolden.png: " << path.string();
    const Aether::Imaging::ImageDiffTolerance tolerance;
    const auto baselineMetrics = Aether::Imaging::ComputeImageDiff(
        goldenRgba.data(), kWidth * 4u, golden.Pixels.data(), golden.Width * 4u,
        kWidth, kHeight);
    EXPECT_TRUE(Aether::Imaging::IsWithinTolerance(baselineMetrics, tolerance))
        << Aether::Imaging::FormatImageDiff(baselineMetrics, tolerance);

    // Local vegetation silhouette perturbations are intentionally subtle on a
    // 320x240 frame, so use a sensitive tolerance to prove each toggle is
    // actually registered by the golden-image comparison.
    Aether::Imaging::ImageDiffTolerance sensitiveTolerance;
    sensitiveTolerance.MaxMeanAbsoluteError = 0.05f;
    sensitiveTolerance.MaxP95ChannelDiff = 2u;
    sensitiveTolerance.MaxOutlierRatio = 0.0005f;

    const std::vector<VegetationCase> perturbations = {
        { "WindEnabled=false", 1.0f, false, true },
        { "DensityScale=0.35", 0.35f, true, true },
        { "LodCrossfadeEnabled=false", 1.0f, true, false },
    };
    for (const auto& item : perturbations)
    {
        const auto candidate = RenderCase(harness, item);
        ASSERT_EQ(candidate.size(), goldenRgba.size()) << item.Name;
        const auto metrics = Aether::Imaging::ComputeImageDiff(
            goldenRgba.data(), kWidth * 4u, candidate.data(), kWidth * 4u,
            kWidth, kHeight);
        std::cout << "[VegetationProbe] " << item.Name << " -> "
                  << Aether::Imaging::FormatImageDiff(metrics, sensitiveTolerance) << std::endl;
        EXPECT_FALSE(Aether::Imaging::IsWithinTolerance(metrics, sensitiveTolerance))
            << item.Name << " was not detected as a regression";
    }
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);
    harness.Shutdown();
}

} // namespace
