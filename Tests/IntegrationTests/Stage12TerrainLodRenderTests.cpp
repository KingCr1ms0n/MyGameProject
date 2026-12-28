#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <memory>
#include <optional>
#include <vector>

#include "Platform/Windows/Win32Window.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITypes.h"
#include "World/Terrain/Chunk/TerrainChunk.h"
#include "World/Terrain/ITerrainQuery.h"

namespace
{

using Aether::Math::Vector3;
using Aether::RHI::RHIFormat;
using Aether::RHI::RHIResourceState;
using Aether::World::ITerrainQuery;
using Aether::World::TerrainChunk;
using Aether::World::TerrainChunkBuilder;
using Aether::World::TerrainChunkConfig;
using Aether::World::TerrainChunkKey;

constexpr uint32_t kWidth = 128;
constexpr uint32_t kHeight = 128;
constexpr uint32_t kRowPitch = 512; // (128 * 4 + 255) & ~255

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

// Analytic heightfield with strong curvature so adjacent coarse/fine LOD edges
// produce visible T-junction gaps unless skirts are enabled.
class AnalyticTerrain final : public ITerrainQuery
{
public:
    float HeightAt(float x, float z) const noexcept override
    {
        (void)x;
        return 18.0f * std::sin(z * 0.5f) + 2.0f * std::cos(z * 0.12f);
    }
    Vector3 NormalAt(float x, float z) const noexcept override
    {
        const float step = 0.25f;
        const float dhdx = (HeightAt(x + step, z) - HeightAt(x - step, z)) / (2.0f * step);
        const float dhdz = (HeightAt(x, z + step) - HeightAt(x, z - step)) / (2.0f * step);
        const float inv = 1.0f / std::sqrt(dhdx * dhdx + 1.0f + dhdz * dhdz);
        return { -dhdx * inv, inv, -dhdz * inv };
    }
    uint32_t LayerAt(float x, float z, float* outWeights,
        uint32_t maxLayers) const noexcept override
    {
        (void)x;
        (void)z;
        const uint32_t count = std::min(4u, maxLayers);
        if (outWeights)
        {
            for (uint32_t i = 0; i < count; ++i) outWeights[i] = 1.0f / count;
        }
        return count;
    }
    bool HasTerrain() const noexcept override { return true; }
};

std::vector<Vector3> MorphVertices(const TerrainChunk& chunk, float alpha)
{
    std::vector<Vector3> morphed = chunk.Vertices;
    const uint32_t surface = chunk.SurfaceVertexCount();
    std::vector<float> deltas(surface, 0.0f);
    for (uint32_t i = 0; i < surface; ++i)
    {
        const float target = chunk.GeomorphHeights[i] +
            (chunk.Vertices[i].Y - chunk.GeomorphHeights[i]) * alpha;
        deltas[i] = target - chunk.Vertices[i].Y;
        morphed[i].Y = target;
    }
    for (uint32_t i = surface; i < morphed.size(); ++i)
    {
        for (uint32_t top = 0; top < surface; ++top)
        {
            if (std::abs(chunk.Vertices[top].X - chunk.Vertices[i].X) < 1e-4f &&
                std::abs(chunk.Vertices[top].Z - chunk.Vertices[i].Z) < 1e-4f)
            {
                morphed[i].Y += deltas[top];
                break;
            }
        }
    }
    return morphed;
}

struct TerrainLodHarness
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

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Terrain LOD Seam Test", kWidth, kHeight))
        {
            return false;
        }
        Device = Aether::RHI::RHICreateDevice(Aether::RHI::RHIBackend::D3D12);
        if (!Device) return false;
        Queue = Device->CreateCommandQueue(Aether::RHI::RHICommandQueueType::Direct);
        if (!Queue) return false;
        Fence = Device->CreateFence();
        if (!Fence) return false;

        const auto vs = ReadShaderBytecode(AETHER_TERRAIN_LOD_VS_PATH);
        const auto ps = ReadShaderBytecode(AETHER_TERRAIN_LOD_PS_PATH);
        if (vs.empty() || ps.empty()) return false;

        Aether::RHI::RHIRootSignatureDesc rootDesc{};
        rootDesc.RootConstantBufferCount = 1;
        RootSignature = Device->CreateRootSignature(rootDesc);
        if (!RootSignature) return false;

        Aether::RHI::RHIGraphicsPipelineDesc pipelineDesc{};
        pipelineDesc.RootSignature = RootSignature.get();
        pipelineDesc.VertexShader = { vs.data(), static_cast<uint32_t>(vs.size()) };
        pipelineDesc.PixelShader = { ps.data(), static_cast<uint32_t>(ps.size()) };
        pipelineDesc.VertexAttributes.push_back(
            { "POSITION", 0, RHIFormat::R32G32B32_FLOAT, 0, 0 });
        pipelineDesc.VertexStrideInBytes = 12;
        pipelineDesc.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
        pipelineDesc.DepthStencilFormat = RHIFormat::D32_FLOAT;
        pipelineDesc.DepthTestEnabled = true;
        pipelineDesc.DepthWriteEnabled = true;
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

        // Nearly top-down with a slight +X tilt: world Z maps to screen X and
        // world X maps to screen Y, so a vertical height gap on the x=128 seam
        // cannot be occluded by terrain at another Z and shows as background.
        const Vector3 f = Vector3(0.35f, 0.90f, 0.0f).Normalize();
        const Vector3 r = Vector3(0.0f, 0.0f, -1.0f);
        const Vector3 u = f.Cross(r).Normalize();
        const float params[20] = {
            128.0f, 0.0f, 64.0f, 0.0f,
            r.X, r.Y, r.Z, 0.0f,
            u.X, u.Y, u.Z, 0.0f,
            f.X, f.Y, f.Z, 0.0f,
            1.0f / 160.0f, 1.0f / 120.0f, 1.0f / 600.0f, 0.0f
        };
        Aether::RHI::RHIBufferDesc cbDesc{};
        cbDesc.SizeInBytes = sizeof(params);
        cbDesc.Usage = Aether::RHI::RHIBufferUsage::Constant;
        cbDesc.CPUAccessible = true;
        ConstantBuffer = Device->CreateBuffer(cbDesc);
        if (!ConstantBuffer) return false;
        void* mapped = ConstantBuffer->Map();
        if (!mapped) return false;
        std::memcpy(mapped, params, sizeof(params));
        ConstantBuffer->Unmap();

        Aether::RHI::RHIBufferDesc rbDesc{};
        rbDesc.SizeInBytes = static_cast<uint64_t>(kRowPitch) * kHeight;
        rbDesc.Usage = Aether::RHI::RHIBufferUsage::Readback;
        rbDesc.CPUAccessible = true;
        Readback = Device->CreateBuffer(rbDesc);
        return Readback != nullptr;
    }

    void Shutdown()
    {
        Readback.reset();
        ConstantBuffer.reset();
        Dsv = {};
        DsvHeap.reset();
        Rtv = {};
        RtvHeap.reset();
        DepthTarget.reset();
        RenderTarget.reset();
        Pipeline.reset();
        RootSignature.reset();
        Fence.reset();
        Queue.reset();
        if (Device) Device->Shutdown();
        Device.reset();
        Window.Shutdown();
    }

    struct DrawChunk
    {
        const TerrainChunk* Chunk = nullptr;
        float MorphAlpha = 1.0f;
    };

    std::vector<uint8_t> Render(const std::vector<DrawChunk>& chunks)
    {
        std::vector<Vector3> vertices;
        std::vector<uint32_t> indices;
        for (const DrawChunk& draw : chunks)
        {
            const TerrainChunk* chunk = draw.Chunk;
            const std::vector<Vector3> morphed = MorphVertices(*chunk, draw.MorphAlpha);
            const uint32_t base = static_cast<uint32_t>(vertices.size());
            vertices.insert(vertices.end(), morphed.begin(), morphed.end());
            for (uint32_t index : chunk->Indices)
            {
                indices.push_back(base + index);
            }
        }
        Aether::RHI::RHIBufferDesc vbDesc{};
        vbDesc.SizeInBytes = vertices.size() * sizeof(Vector3);
        vbDesc.Usage = Aether::RHI::RHIBufferUsage::Vertex;
        vbDesc.CPUAccessible = true;
        auto vb = Device->CreateBuffer(vbDesc);
        if (!vb) return {};
        void* vbMapped = vb->Map();
        if (!vbMapped) return {};
        std::memcpy(vbMapped, vertices.data(), vbDesc.SizeInBytes);
        vb->Unmap();

        Aether::RHI::RHIBufferDesc ibDesc{};
        ibDesc.SizeInBytes = indices.size() * sizeof(uint32_t);
        ibDesc.Usage = Aether::RHI::RHIBufferUsage::Index;
        ibDesc.CPUAccessible = true;
        auto ib = Device->CreateBuffer(ibDesc);
        if (!ib) return {};
        void* ibMapped = ib->Map();
        if (!ibMapped) return {};
        std::memcpy(ibMapped, indices.data(), ibDesc.SizeInBytes);
        ib->Unmap();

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
        list->SetVertexBuffer(0, *vb);
        list->SetIndexBuffer(*ib, 0, RHIFormat::R32_UINT);
        list->DrawIndexed(static_cast<uint32_t>(indices.size()));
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

bool IsClearColor(const std::vector<uint8_t>& rgba, std::size_t i)
{
    return rgba[i] == 255 && rgba[i + 1] == 0 && rgba[i + 2] == 255;
}

// Counts newly exposed background pixels relative to the skirted reference.
// Comparing against the reference excludes the outside terrain background.
uint32_t CountNewCrackPixels(
    const std::vector<uint8_t>& reference, const std::vector<uint8_t>& candidate)
{
    uint32_t cracks = 0;
    for (std::size_t i = 0; i + 3u < candidate.size(); i += 4u)
    {
        if (!IsClearColor(reference, i) && IsClearColor(candidate, i))
        {
            ++cracks;
        }
    }
    return cracks;
}

struct CompareStats
{
    double Mae = 0.0;
    double P95 = 0.0;
    double OutlierRatio = 0.0;
};

CompareStats CompareImages(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b)
{
    CompareStats stats;
    if (a.size() != b.size() || a.empty()) return stats;
    std::vector<int> errors;
    errors.reserve(a.size() / 4u);
    uint32_t outliers = 0;
    for (std::size_t i = 0; i < a.size(); i += 4u)
    {
        const int diff = std::max({ std::abs(static_cast<int>(a[i]) - b[i]),
            std::abs(static_cast<int>(a[i + 1]) - b[i + 1]),
            std::abs(static_cast<int>(a[i + 2]) - b[i + 2]) });
        errors.push_back(diff);
        stats.Mae += diff;
        if (diff > 20) ++outliers;
    }
    stats.Mae /= static_cast<double>(errors.size());
    stats.OutlierRatio = static_cast<double>(outliers) / errors.size();
    std::sort(errors.begin(), errors.end());
    stats.P95 = errors[static_cast<std::size_t>(errors.size() * 0.95)];
    return stats;
}

TEST(Stage12TerrainLodRender, LodSwitchStaysWithinToleranceAndSkirtsHideSeamCracks)
{
    TerrainLodHarness harness;
    ASSERT_TRUE(harness.Initialize());

    AnalyticTerrain terrain;
    TerrainChunkConfig config;
    config.RootSize = 256.0f;
    config.RootSegments = 16;
    config.MaxDepth = 4;
    config.SkirtDepth = 20.0f;
    config.EnableSkirts = true;
    config.EnableGeomorph = true;

    // Skirts are only emitted on edges that actually border a finer neighbor.
    // Here the coarse left chunk borders finer right chunks on its east edge.
    TerrainChunkConfig coarseConfig = config;
    coarseConfig.SkirtEdges[0] = false;
    coarseConfig.SkirtEdges[1] = false;
    coarseConfig.SkirtEdges[2] = false;
    coarseConfig.SkirtEdges[3] = true;
    TerrainChunkConfig uniformConfig = config;
    uniformConfig.EnableSkirts = false;

    // Left half at level 1, right half split into four level-2 children:
    // adjacent LOD difference is exactly 1 along the seam x = 128.
    TerrainChunk leftCoarse;
    ASSERT_TRUE(TerrainChunkBuilder::Build(terrain, { 1, 0, 0 }, coarseConfig, leftCoarse));
    std::vector<TerrainChunk> rightFine(4);
    const TerrainChunkKey rightKeys[4] = {
        { 2, 2, 0 }, { 2, 3, 0 }, { 2, 2, 1 }, { 2, 3, 1 }
    };
    for (uint32_t i = 0; i < 4u; ++i)
    {
        ASSERT_TRUE(TerrainChunkBuilder::Build(terrain, rightKeys[i], uniformConfig, rightFine[i]));
    }

    using DrawChunk = TerrainLodHarness::DrawChunk;
    std::vector<DrawChunk> base = { { &leftCoarse, 1.0f } };
    for (const auto& chunk : rightFine) base.push_back({ &chunk, 1.0f });
    const auto baseline = harness.Render(base);
    ASSERT_EQ(baseline.size(), static_cast<std::size_t>(kWidth) * kHeight * 4u);

    // LOD switch: replace coarse left with four level-2 chunks morphed to the
    // coarse surface (alpha = 0). Visual output must stay within golden tolerance.
    TerrainChunk leftFine[4];
    const TerrainChunkKey leftKeys[4] = {
        { 2, 0, 0 }, { 2, 1, 0 }, { 2, 0, 1 }, { 2, 1, 1 }
    };
    TerrainChunkConfig leftFineSkirtConfig = uniformConfig;
    leftFineSkirtConfig.EnableSkirts = true;
    for (bool& edge : leftFineSkirtConfig.SkirtEdges) edge = false;
    leftFineSkirtConfig.SkirtEdges[3] = true; // east seam only
    for (uint32_t i = 0; i < 4u; ++i)
    {
        const TerrainChunkConfig& cfg = leftKeys[i].X == 1u
            ? leftFineSkirtConfig : uniformConfig;
        ASSERT_TRUE(TerrainChunkBuilder::Build(terrain, leftKeys[i], cfg, leftFine[i]));
    }
    std::vector<DrawChunk> switched;
    for (const auto& chunk : leftFine) switched.push_back({ &chunk, 0.0f });
    for (const auto& chunk : rightFine) switched.push_back({ &chunk, 1.0f });
    const auto morphed = harness.Render(switched);
    const CompareStats compare = CompareImages(baseline, morphed);
    EXPECT_LE(compare.Mae, 1.0) << "LOD switch MAE";
    EXPECT_LE(compare.P95, 6.0) << "LOD switch P95";
    EXPECT_LE(compare.OutlierRatio, 0.005) << "LOD switch outlier ratio";
    EXPECT_LE(CountNewCrackPixels(baseline, morphed), 16u);

    // Perturbation: disabling the coarse chunk's east seam skirt exposes cracks.
    TerrainChunk leftNoSkirt;
    ASSERT_TRUE(TerrainChunkBuilder::Build(terrain, { 1, 0, 0 }, uniformConfig, leftNoSkirt));
    std::vector<DrawChunk> cracked = { { &leftNoSkirt, 1.0f } };
    for (const auto& chunk : rightFine) cracked.push_back({ &chunk, 1.0f });
    const auto withoutSkirts = harness.Render(cracked);
    EXPECT_GT(CountNewCrackPixels(baseline, withoutSkirts), 32u);
    EXPECT_EQ(harness.Device->GetDebugErrorCount(), 0u);

    harness.Shutdown();
}

} // namespace
