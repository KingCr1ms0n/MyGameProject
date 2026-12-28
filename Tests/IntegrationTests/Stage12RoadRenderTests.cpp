#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <vector>

#include "Core/Imaging/ImageDiff.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Road/RoadRenderer.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "Resource/Import/ImageCodec.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITypes.h"
#include "World/Spline/RoadSystem.h"
#include "World/Spline/RoadTypes.h"
#include "World/Terrain/ITerrainQuery.h"

namespace
{

using Aether::Math::Matrix4x4;
using Aether::Math::Vector3;
using Aether::Renderer::RoadConstants;
using Aether::Renderer::RoadRenderer;
using Aether::Renderer::ShaderCompiler;
using Aether::RHI::RHIFormat;
using Aether::RHI::RHIResourceState;
using Aether::World::ITerrainQuery;
using Aether::World::RoadConfig;
using Aether::World::RoadControlPoint;
using Aether::World::RoadSystem;

constexpr uint32_t kWidth = 320;
constexpr uint32_t kHeight = 240;
constexpr uint32_t kRowPitch = 1280; // (320 * 4 + 255) & ~255

const std::filesystem::path GoldenPath()
{
#ifdef AETHER_BASELINE_DIR
    return std::filesystem::path(AETHER_BASELINE_DIR) / "RoadGolden.png";
#else
    return std::filesystem::path("Tests/Baselines/RoadGolden.png");
#endif
}

class HillTerrain final : public ITerrainQuery
{
public:
    float HeightAt(float x, float z) const noexcept override
    {
        return 1.6f * std::sin(x * 0.055f) +
               2.1f * std::cos(z * 0.045f) +
               0.02f * x;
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

struct TerrainProbeVertex
{
    Vector3 Position;
    Vector3 Normal;
};
static_assert(sizeof(TerrainProbeVertex) == 24, "TerrainProbeVertex layout mismatch");

struct RoadHarness
{
    Aether::Win32Window Window;
    std::unique_ptr<Aether::RHI::RHIDevice> Device;
    std::unique_ptr<Aether::RHI::RHICommandQueue> Queue;
    std::unique_ptr<Aether::RHI::RHIFence> Fence;
    ShaderCompiler Compiler;
    RoadRenderer Surface;
    std::unique_ptr<Aether::RHI::RHIRootSignature> TerrainRoot;
    std::unique_ptr<Aether::RHI::RHIPipelineState> TerrainPipeline;
    std::unique_ptr<Aether::RHI::RHIBuffer> TerrainConstants;
    std::unique_ptr<Aether::RHI::RHIBuffer> TerrainVertices;
    std::unique_ptr<Aether::RHI::RHIBuffer> TerrainIndices;
    uint32_t TerrainIndexCount = 0;
    std::unique_ptr<Aether::RHI::RHITexture> RenderTarget;
    std::unique_ptr<Aether::RHI::RHITexture> DepthTarget;
    std::unique_ptr<Aether::RHI::RHIDescriptorHeap> RtvHeap;
    std::unique_ptr<Aether::RHI::RHIDescriptorHeap> DsvHeap;
    Aether::RHI::RHIDescriptorHandle Rtv;
    Aether::RHI::RHIDescriptorHandle Dsv;
    std::unique_ptr<Aether::RHI::RHIBuffer> Readback;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Road Regression", kWidth, kHeight))
        {
            return false;
        }
        Device = Aether::RHI::RHICreateDevice(Aether::RHI::RHIBackend::D3D12);
        if (!Device) return false;
        Queue = Device->CreateCommandQueue(Aether::RHI::RHICommandQueueType::Direct);
        Fence = Device->CreateFence();
        if (!Queue || !Fence) return false;
        if (!Compiler.Initialize()) return false;

        if (!Surface.Initialize(*Device, Compiler, AETHER_ROAD_SHADER_PATH,
                RHIFormat::R8G8B8A8_UNORM, RHIFormat::D32_FLOAT))
        {
            return false;
        }

        const auto vs = Compiler.CompileFile(
            AETHER_ROAD_TERRAIN_PROBE_SHADER_PATH, "VSMain", "vs_6_0");
        const auto ps = Compiler.CompileFile(
            AETHER_ROAD_TERRAIN_PROBE_SHADER_PATH, "PSMain", "ps_6_0");
        if (vs.Bytecode.empty() || ps.Bytecode.empty()) return false;
        Aether::RHI::RHIRootSignatureDesc rootDesc{};
        rootDesc.RootConstantBufferCount = 1;
        TerrainRoot = Device->CreateRootSignature(rootDesc);
        if (!TerrainRoot) return false;
        Aether::RHI::RHIGraphicsPipelineDesc pipelineDesc{};
        pipelineDesc.RootSignature = TerrainRoot.get();
        pipelineDesc.VertexShader = { vs.Bytecode.data(), static_cast<uint32_t>(vs.Bytecode.size()) };
        pipelineDesc.PixelShader = { ps.Bytecode.data(), static_cast<uint32_t>(ps.Bytecode.size()) };
        pipelineDesc.VertexAttributes = {
            { "POSITION", 0, RHIFormat::R32G32B32_FLOAT, 0, 0 },
            { "NORMAL",   0, RHIFormat::R32G32B32_FLOAT, 0, 12 }
        };
        pipelineDesc.VertexStrideInBytes = sizeof(TerrainProbeVertex);
        pipelineDesc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
        pipelineDesc.DepthStencilFormat = RHIFormat::D32_FLOAT;
        pipelineDesc.CullMode = Aether::RHI::RHICullMode::None;
        pipelineDesc.DepthTestEnabled = true;
        pipelineDesc.DepthWriteEnabled = true;
        TerrainPipeline = Device->CreateGraphicsPipeline(pipelineDesc);
        if (!TerrainPipeline) return false;

        Aether::RHI::RHIBufferDesc cbDesc{};
        cbDesc.SizeInBytes = 80;
        cbDesc.Usage = Aether::RHI::RHIBufferUsage::Constant;
        cbDesc.CPUAccessible = true;
        cbDesc.DebugName = "OW015TerrainProbeConstants";
        TerrainConstants = Device->CreateBuffer(cbDesc);
        if (!TerrainConstants) return false;

        if (!BuildTerrainMesh()) return false;

        Aether::RHI::RHITextureDesc colorDesc{};
        colorDesc.Width = kWidth;
        colorDesc.Height = kHeight;
        colorDesc.Format = RHIFormat::R8G8B8A8_UNORM;
        colorDesc.Usage = Aether::RHI::RHITextureUsage::RenderTarget;
        colorDesc.InitialState = RHIResourceState::RenderTarget;
        colorDesc.ClearColor = std::array<float, 4>{ 0.05f, 0.08f, 0.12f, 1.0f };
        RenderTarget = Device->CreateTexture(colorDesc);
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

        Aether::RHI::RHIBufferDesc rbDesc{};
        rbDesc.SizeInBytes = static_cast<uint64_t>(kRowPitch) * kHeight;
        rbDesc.Usage = Aether::RHI::RHIBufferUsage::Readback |
                       Aether::RHI::RHIBufferUsage::CopyDest;
        rbDesc.CPUAccessible = true;
        Readback = Device->CreateBuffer(rbDesc);
        return Readback != nullptr;
    }

    bool BuildTerrainMesh()
    {
        constexpr uint32_t kGrid = 64u;
        constexpr uint32_t kStride = kGrid + 1u;
        HillTerrain terrain;
        std::vector<TerrainProbeVertex> vertices;
        vertices.reserve(static_cast<std::size_t>(kStride) * kStride);
        for (uint32_t j = 0; j < kStride; ++j)
        {
            const float z = static_cast<float>(j) / kGrid * 128.0f;
            for (uint32_t i = 0; i < kStride; ++i)
            {
                const float x = static_cast<float>(i) / kGrid * 128.0f;
                vertices.push_back({ { x, terrain.HeightAt(x, z), z },
                                     terrain.NormalAt(x, z) });
            }
        }
        std::vector<uint32_t> indices;
        indices.reserve(static_cast<std::size_t>(kGrid) * kGrid * 6u);
        for (uint32_t j = 0; j < kGrid; ++j)
        {
            for (uint32_t i = 0; i < kGrid; ++i)
            {
                const uint32_t i00 = j * kStride + i;
                const uint32_t i10 = (j + 1u) * kStride + i;
                const uint32_t i01 = j * kStride + i + 1u;
                const uint32_t i11 = (j + 1u) * kStride + i + 1u;
                indices.push_back(i00);
                indices.push_back(i10);
                indices.push_back(i01);
                indices.push_back(i01);
                indices.push_back(i10);
                indices.push_back(i11);
            }
        }
        TerrainIndexCount = static_cast<uint32_t>(indices.size());

        Aether::RHI::RHIBufferDesc vbDesc{};
        vbDesc.SizeInBytes = static_cast<uint64_t>(vertices.size()) * sizeof(TerrainProbeVertex);
        vbDesc.Usage = Aether::RHI::RHIBufferUsage::Vertex;
        vbDesc.CPUAccessible = true;
        vbDesc.DebugName = "OW015TerrainProbeVertices";
        TerrainVertices = Device->CreateBuffer(vbDesc);
        void* vbMapped = TerrainVertices ? TerrainVertices->Map() : nullptr;
        if (!vbMapped) return false;
        std::memcpy(vbMapped, vertices.data(),
            static_cast<std::size_t>(vertices.size()) * sizeof(TerrainProbeVertex));
        TerrainVertices->Unmap();

        Aether::RHI::RHIBufferDesc ibDesc{};
        ibDesc.SizeInBytes = static_cast<uint64_t>(indices.size()) * sizeof(uint32_t);
        ibDesc.Usage = Aether::RHI::RHIBufferUsage::Index;
        ibDesc.CPUAccessible = true;
        ibDesc.DebugName = "OW015TerrainProbeIndices";
        TerrainIndices = Device->CreateBuffer(ibDesc);
        void* ibMapped = TerrainIndices ? TerrainIndices->Map() : nullptr;
        if (!ibMapped) return false;
        std::memcpy(ibMapped, indices.data(),
            static_cast<std::size_t>(indices.size()) * sizeof(uint32_t));
        TerrainIndices->Unmap();
        return true;
    }

    void Shutdown()
    {
        Surface.Shutdown();
        Compiler.Shutdown();
        Readback.reset();
        Dsv = {};
        DsvHeap.reset();
        Rtv = {};
        RtvHeap.reset();
        DepthTarget.reset();
        RenderTarget.reset();
        TerrainIndices.reset();
        TerrainVertices.reset();
        TerrainConstants.reset();
        TerrainPipeline.reset();
        TerrainRoot.reset();
        Fence.reset();
        Queue.reset();
        if (Device) Device->Shutdown();
        Device.reset();
        Window.Shutdown();
    }

    std::vector<uint8_t> Render(const RoadConstants& constants, bool includeRoad)
    {
        struct TerrainProbeConstants
        {
            Matrix4x4 ViewProjection;
            std::array<float, 4> Params;
        };
        TerrainProbeConstants terrainConstants{};
        terrainConstants.ViewProjection = constants.ViewProjection;
        terrainConstants.Params = { 1.0f, 1.0f, 0.0f, 0.0f };
        void* terrainMapped = TerrainConstants->Map();
        if (!terrainMapped) return {};
        std::memcpy(terrainMapped, &terrainConstants, sizeof(terrainConstants));
        TerrainConstants->Unmap();
        Surface.SetConstants(0, constants);

        auto list = Device->CreateCommandList(Aether::RHI::RHICommandQueueType::Direct);
        if (!list || !list->Reset()) return {};
        list->SetViewport(0.0f, 0.0f, kWidth, kHeight);
        list->SetScissorRect(0, 0, kWidth, kHeight);
        constexpr float clearColor[4] = { 0.05f, 0.08f, 0.12f, 1.0f };
        list->SetRenderTarget(Rtv, Dsv);
        list->ClearRenderTarget(Rtv, clearColor);
        list->ClearDepthStencil(Dsv, 1.0f);

        list->SetPipelineState(*TerrainPipeline);
        list->SetRootSignature(*TerrainRoot);
        list->SetGraphicsRootConstantBuffer(0, *TerrainConstants);
        list->SetVertexBuffer(0, *TerrainVertices);
        list->SetIndexBuffer(*TerrainIndices, 0, RHIFormat::R32_UINT);
        list->DrawIndexed(TerrainIndexCount, 1);

        if (includeRoad) Surface.Draw(*list, 0);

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

struct RoadCase
{
    const char* Name;
    float MaterialBlend = 1.0f;
    float ShoulderEnabled = 1.0f;
    float ConformBias = 0.0f;
    float WidthScale = 1.0f;
};

std::vector<RoadControlPoint> MakeRoadPoints(float widthScale)
{
    const float width = 7.0f * widthScale;
    const float shoulder = 1.2f * widthScale;
    return {
        { { 16.0f, 0.0f, 12.0f }, width, shoulder, 0.0f, 0.0f },
        { { 40.0f, 0.0f, 36.0f }, width, shoulder, 0.04f, 0.0f },
        { { 72.0f, 0.0f, 68.0f }, width, shoulder, 0.0f, 0.0f },
        { { 104.0f, 0.0f, 108.0f }, width, shoulder, 0.0f, 0.0f }
    };
}

Matrix4x4 TopDownViewProjection()
{
    constexpr float sx = 2.0f / 128.0f;
    constexpr float sz = 2.0f / 128.0f;
    // Orthographic top-down: screen X = world X, screen Y = world Z,
    // depth = (8 - worldY) / 16 so all terrain/road heights stay inside [0,1]
    // and higher surfaces win the depth test.
    return Matrix4x4(std::array<float, 16>{
        sx, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, -1.0f / 16.0f, 0.0f,
        0.0f, sz, 0.0f, 0.0f,
        -64.0f * sx, -64.0f * sz, 0.5f, 1.0f });
}

RoadConstants MakeConstants(const RoadCase& item)
{
    RoadConstants c{};
    c.ViewProjection = TopDownViewProjection();
    c.CameraParams = { 64.0f, 64.0f, 64.0f, 1.0f };
    c.SunParams = { 0.45f, 0.82f, 0.35f, 1.0f };
    c.RoadParams = { item.MaterialBlend, item.ShoulderEnabled,
                     item.ConformBias, 4.0f };
    c.FogParams = { 0.45f, 0.55f, 0.65f, 0.0f };
    return c;
}

Aether::Renderer::RoadSurfaceMesh ToSurfaceMesh(
    const Aether::World::RoadMeshData& src)
{
    static_assert(sizeof(Aether::World::RoadVertex) ==
                  sizeof(Aether::Renderer::RoadSurfaceVertex),
        "World and Renderer road vertex layouts must match");
    Aether::Renderer::RoadSurfaceMesh out;
    out.Vertices.resize(src.Vertices.size());
    if (!src.Vertices.empty())
    {
        std::memcpy(out.Vertices.data(), src.Vertices.data(),
            src.Vertices.size() * sizeof(Aether::World::RoadVertex));
    }
    out.Indices = src.Indices;
    return out;
}

struct RoadBuildResult
{
    std::vector<std::array<float, 2>> CenterPixels;
    Vector3 Camera{ 64.0f, 64.0f, 64.0f };
};

RoadBuildResult BuildAndUpload(RoadHarness& harness, const RoadCase& item)
{
    HillTerrain terrain;
    RoadConfig config;
    config.CellSize = 64.0f;
    config.StationSpacing = 1.5f;
    config.ConformOffset = 0.05f;
    RoadSystem system;
    system.Initialize(&terrain, config);
    if (!system.AddRoad(1u, MakeRoadPoints(item.WidthScale))) return {};
    uint32_t cellId = 1u;
    for (int32_t z = 0; z < 2; ++z)
    {
        for (int32_t x = 0; x < 2; ++x)
        {
            system.ActivateCell(cellId++, x, z);
        }
    }
    system.Update({ 64.0f, 64.0f, 64.0f });
    EXPECT_FALSE(system.GetMesh().IsEmpty());
    EXPECT_LE(system.GetStats().MaxClearanceError, 1e-4f);
    EXPECT_TRUE(harness.Surface.Upload(ToSurfaceMesh(system.GetMesh())));

    RoadBuildResult result;
    const auto& stations = system.GetConform().GetStations();
    const Matrix4x4 vp = TopDownViewProjection();
    constexpr std::size_t kCenterColumn = 5u; // normalized lateral = 0
    // Only sample interior stations so each projected pixel lies strictly
    // inside a ribbon quad (endpoints sit on the boundary of the last quad).
    for (std::size_t s = 1u; s + 1u < stations.size(); ++s)
    {
        const auto& station = stations[s];
        const auto& sample = station.Samples[kCenterColumn];
        const auto& p = station.Frame.Position;
        const Vector3 world{
            p.X + station.Frame.Right.X * sample.Lateral,
            sample.SurfaceHeight,
            p.Z + station.Frame.Right.Z * sample.Lateral
        };
        // Row-vector transform v' = v * M, then perspective divide (w = 1).
        const float ndcX = world.X * vp.At(0, 0) + vp.At(3, 0);
        const float ndcY = world.Z * vp.At(2, 1) + vp.At(3, 1);
        const float px = (ndcX * 0.5f + 0.5f) * static_cast<float>(kWidth);
        const float py = (1.0f - (ndcY * 0.5f + 0.5f)) * static_cast<float>(kHeight);
        if (px >= 2.0f && px < kWidth - 2.0f && py >= 2.0f && py < kHeight - 2.0f)
        {
            result.CenterPixels.push_back({ px, py });
        }
    }
    return result;
}

TEST(Stage12RoadRender, RoadMatchesGoldenDetectsPerturbationsAndNeverIntersectsTerrain)
{
    RoadHarness harness;
    ASSERT_TRUE(harness.Initialize());

    const RoadCase baseline = { "baseline", 1.0f, 1.0f, 0.0f, 1.0f };
    const auto centers = BuildAndUpload(harness, baseline);
    ASSERT_GT(centers.CenterPixels.size(), 25u);
    const auto terrainOnly = harness.Render(MakeConstants(baseline), false);
    ASSERT_EQ(terrainOnly.size(), static_cast<std::size_t>(kWidth) * kHeight * 4u);
    const auto goldenRgba = harness.Render(MakeConstants(baseline), true);
    ASSERT_EQ(goldenRgba.size(), terrainOnly.size());

    // Pixel-level no-interpenetration assertion: every projected road center
    // must win the depth test against the analytic terrain mesh.
    uint32_t visibleCenterPixels = 0;
    for (const auto& pixel : centers.CenterPixels)
    {
        const int32_t px = static_cast<int32_t>(pixel[0]);
        const int32_t py = static_cast<int32_t>(pixel[1]);
        const std::size_t offset = (static_cast<std::size_t>(py) * kWidth + px) * 4u;
        const int diff =
            std::abs(static_cast<int>(goldenRgba[offset]) - static_cast<int>(terrainOnly[offset])) +
            std::abs(static_cast<int>(goldenRgba[offset + 1]) - static_cast<int>(terrainOnly[offset + 1])) +
            std::abs(static_cast<int>(goldenRgba[offset + 2]) - static_cast<int>(terrainOnly[offset + 2]));
        if (diff > 24) ++visibleCenterPixels;
        // Terrain probe is green-dominant; paved road must not show terrain bleed-through.
        EXPECT_LT(static_cast<int>(goldenRgba[offset + 1]),
                  static_cast<int>(goldenRgba[offset]) + 24)
            << "Terrain visible through road center at (" << px << "," << py << ")";
    }
    EXPECT_EQ(visibleCenterPixels, centers.CenterPixels.size())
        << "Road centerline was occluded by terrain at some pixels";

    const auto path = GoldenPath();
    char* envValue = nullptr;
    _dupenv_s(&envValue, nullptr, "AETHER_CAPTURE_ROAD_GOLDEN");
    const bool captureGolden = envValue != nullptr;
    std::free(envValue);
    if (captureGolden)
    {
        ASSERT_TRUE(Aether::Resource::SavePngRGBA8(
            path, kWidth, kHeight, goldenRgba.data()));
        std::cout << "[RoadGolden] Captured " << path.string() << std::endl;
    }
    const auto golden = Aether::Resource::LoadPngRGBA8(path);
    ASSERT_TRUE(golden.Valid()) << "Missing RoadGolden.png: " << path.string();
    const Aether::Imaging::ImageDiffTolerance tolerance;
    const auto baselineMetrics = Aether::Imaging::ComputeImageDiff(
        goldenRgba.data(), kWidth * 4u, golden.Pixels.data(), golden.Width * 4u,
        kWidth, kHeight);
    EXPECT_TRUE(Aether::Imaging::IsWithinTolerance(baselineMetrics, tolerance))
        << Aether::Imaging::FormatImageDiff(baselineMetrics, tolerance);

    const std::vector<RoadCase> perturbations = {
        { "MaterialBlendDisabled", 0.0f, 1.0f, 0.0f, 1.0f },
        { "ShoulderDisabled",      1.0f, 0.0f, 0.0f, 1.0f },
        { "ConformBiasDipped",     1.0f, 1.0f, -0.06f, 1.0f },
        { "RoadWidthHalved",       1.0f, 1.0f, 0.0f, 0.5f }
    };
    for (const auto& item : perturbations)
    {
        BuildAndUpload(harness, item);
        const auto candidate = harness.Render(MakeConstants(item), true);
        ASSERT_EQ(candidate.size(), goldenRgba.size()) << item.Name;
        const auto metrics = Aether::Imaging::ComputeImageDiff(
            goldenRgba.data(), kWidth * 4u, candidate.data(), kWidth * 4u,
            kWidth, kHeight);
        std::cout << "[RoadProbe] " << item.Name << " -> "
                  << Aether::Imaging::FormatImageDiff(metrics, tolerance) << std::endl;
        EXPECT_FALSE(Aether::Imaging::IsWithinTolerance(metrics, tolerance))
            << item.Name << " was not detected as a regression";
    }
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);
    harness.Shutdown();
}

} // namespace
