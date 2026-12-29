#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <numeric>
#include <vector>

#include "Editor/Tools/EnvironmentBrush.h"
#include "Editor/Tools/EnvironmentEditDocument.h"
#include "Editor/Tools/EnvironmentToolset.h"
#include "Editor/Tools/Rendering/EnvironmentPreview.h"
#include "Editor/UI/EditorCommandStack.h"
#include "Platform/Windows/Win32Window.h"
#include "Renderer/Geometry/Mesh.h"
#include "Renderer/Shader/ShaderCompiler.h"
#include "RHI/RHICommandList.h"
#include "RHI/RHICommandQueue.h"
#include "RHI/RHIDescriptor.h"
#include "RHI/RHIDevice.h"
#include "RHI/RHIFence.h"
#include "RHI/RHIPipeline.h"
#include "RHI/RHITypes.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/Serialization/SceneSerializer.h"
#include "World/Spline/RoadSystem.h"
#include "World/Terrain/TerrainHeightfield.h"
#include "World/Water/WaterSystem.h"

namespace
{

using Aether::Math::Vector3;
using Aether::RHI::RHIFormat;
using Aether::RHI::RHIResourceState;
using Aether::Renderer::MeshData;
using Aether::Renderer::ShaderCompiler;
using Aether::Editor::EnvironmentBrushSettings;
using Aether::Editor::EnvironmentEditDocument;
using Aether::Editor::EnvironmentToolKind;
using Aether::Editor::EnvironmentToolset;
using Aether::Editor::EditorCommandStack;
using Aether::Editor::EnvironmentPreview;
using SceneWorld = Aether::Scene::World;

constexpr uint32_t kWidth = 240;
constexpr uint32_t kHeight = 180;
constexpr uint32_t kRowPitch = 1024; // ((240 * 4 + 255) & ~255), 256-byte aligned

// Row-vector orthographic top-down projection over XZ [0,128]^2 with Y in
// [-12,12] mapped to depth (higher Y is nearer the camera).
constexpr std::array<float, 16> kViewProj = {
    2.0f / 128.0f, 0.0f,  0.0f,        0.0f,
    0.0f,          0.0f, -1.0f / 24.0f, 0.0f,
    0.0f,         -2.0f / 128.0f, 0.0f, 0.0f,
    -1.0f,         1.0f,  0.5f,        1.0f
};

EnvironmentEditDocument MakeDocument()
{
    EnvironmentEditDocument::Settings cfg;
    cfg.TerrainResolution = 33u;
    cfg.TerrainWorldSize = 128.0f;
    cfg.DensityResolution = 33u;
    cfg.DensityWorldSize = 128.0f;
    cfg.CellSize = 64.0f;
    EnvironmentEditDocument doc;
    doc.Initialize(cfg);
    return doc;
}

struct EnvironmentRenderHarness
{
    Aether::Win32Window Window;
    std::unique_ptr<Aether::RHI::RHIDevice> Device;
    std::unique_ptr<Aether::RHI::RHICommandQueue> Queue;
    std::unique_ptr<Aether::RHI::RHIFence> Fence;
    ShaderCompiler Compiler;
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
    std::vector<std::unique_ptr<Aether::RHI::RHIBuffer>> Transient;

    bool Initialize()
    {
        if (!Window.Initialize(L"AetherEngine Environment Editor Regression", kWidth, kHeight))
        {
            return false;
        }
        Device = Aether::RHI::RHICreateDevice(Aether::RHI::RHIBackend::D3D12);
        if (!Device) return false;
        Queue = Device->CreateCommandQueue(Aether::RHI::RHICommandQueueType::Direct);
        Fence = Device->CreateFence();
        if (!Queue || !Fence || !Compiler.Initialize()) return false;

        const auto vs = Compiler.CompileFile(AETHER_ENV_EDITOR_PROBE_SHADER_PATH,
            "VSMain", "vs_6_0");
        const auto ps = Compiler.CompileFile(AETHER_ENV_EDITOR_PROBE_SHADER_PATH,
            "PSMain", "ps_6_0");
        if (!vs.Success || !ps.Success) return false;

        Aether::RHI::RHIRootSignatureDesc rootDesc{};
        rootDesc.RootConstantBufferCount = 1;
        RootSignature = Device->CreateRootSignature(rootDesc);
        if (!RootSignature) return false;

        Aether::RHI::RHIGraphicsPipelineDesc pso{};
        pso.RootSignature = RootSignature.get();
        pso.VertexShader = { vs.Bytecode.data(), static_cast<uint32_t>(vs.Bytecode.size()) };
        pso.PixelShader = { ps.Bytecode.data(), static_cast<uint32_t>(ps.Bytecode.size()) };
        pso.VertexAttributes.push_back({ "POSITION", 0, RHIFormat::R32G32B32_FLOAT, 0, 0 });
        pso.VertexAttributes.push_back({ "COLOR", 0, RHIFormat::R32G32B32A32_FLOAT, 0, 48 });
        pso.VertexStrideInBytes = sizeof(Aether::Renderer::Vertex);
        pso.ColorTargetFormat = RHIFormat::R8G8B8A8_UNORM;
        pso.DepthStencilFormat = RHIFormat::D32_FLOAT;
        pso.DepthTestEnabled = true;
        pso.DepthWriteEnabled = true;
        pso.CullMode = Aether::RHI::RHICullMode::None;
        Pipeline = Device->CreateGraphicsPipeline(pso);
        if (!Pipeline) return false;

        Aether::RHI::RHITextureDesc colorDesc{};
        colorDesc.Width = kWidth;
        colorDesc.Height = kHeight;
        colorDesc.Format = RHIFormat::R8G8B8A8_UNORM;
        colorDesc.Usage = Aether::RHI::RHITextureUsage::RenderTarget;
        colorDesc.InitialState = RHIResourceState::RenderTarget;
        colorDesc.ClearColor = std::array<float, 4>{ 0.05f, 0.08f, 0.14f, 1.0f };
        RenderTarget = Device->CreateTexture(colorDesc);
        Aether::RHI::RHITextureDesc depthDesc{};
        depthDesc.Width = kWidth;
        depthDesc.Height = kHeight;
        depthDesc.Format = RHIFormat::D32_FLOAT;
        depthDesc.Usage = Aether::RHI::RHITextureUsage::DepthStencil;
        depthDesc.InitialState = RHIResourceState::DepthWrite;
        DepthTarget = Device->CreateTexture(depthDesc);
        if (!RenderTarget || !DepthTarget) return false;

        Aether::RHI::RHIDescriptorHeapDesc rtvDesc{};
        rtvDesc.Type = Aether::RHI::RHIDescriptorHeapType::RTV;
        rtvDesc.Capacity = 1;
        RtvHeap = Device->CreateDescriptorHeap(rtvDesc);
        Aether::RHI::RHIDescriptorHeapDesc dsvDesc{};
        dsvDesc.Type = Aether::RHI::RHIDescriptorHeapType::DSV;
        dsvDesc.Capacity = 1;
        DsvHeap = Device->CreateDescriptorHeap(dsvDesc);
        if (!RtvHeap || !DsvHeap) return false;
        Rtv = RtvHeap->CreateRenderTargetView(*RenderTarget, 0);
        Dsv = DsvHeap->CreateDepthStencilView(*DepthTarget, 0);
        if (!Rtv.Valid || !Dsv.Valid) return false;

        Aether::RHI::RHIBufferDesc cbDesc{};
        cbDesc.SizeInBytes = sizeof(kViewProj);
        cbDesc.Usage = Aether::RHI::RHIBufferUsage::Constant;
        cbDesc.CPUAccessible = true;
        ConstantBuffer = Device->CreateBuffer(cbDesc);
        if (!ConstantBuffer) return false;
        void* mapped = ConstantBuffer->Map();
        if (!mapped) return false;
        std::memcpy(mapped, kViewProj.data(), sizeof(kViewProj));
        ConstantBuffer->Unmap();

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
        Transient.clear();
        Compiler.Shutdown();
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

    std::vector<uint8_t> Render(const std::vector<MeshData>& meshes)
    {
        Transient.clear();
        auto list = Device->CreateCommandList(Aether::RHI::RHICommandQueueType::Direct);
        if (!list || !list->Reset()) return {};
        list->SetViewport(0.0f, 0.0f, kWidth, kHeight);
        list->SetScissorRect(0, 0, kWidth, kHeight);
        list->SetRenderTarget(Rtv, Dsv);
        constexpr float clear[4] = { 0.05f, 0.08f, 0.14f, 1.0f };
        list->ClearRenderTarget(Rtv, clear);
        list->ClearDepthStencil(Dsv, 1.0f);
        list->SetRootSignature(*RootSignature);
        list->SetPipelineState(*Pipeline);
        list->SetGraphicsRootConstantBuffer(0, *ConstantBuffer);

        for (const auto& mesh : meshes)
        {
            if (mesh.Vertices.empty() || mesh.Indices.empty()) continue;
            Aether::RHI::RHIBufferDesc vbDesc{};
            vbDesc.SizeInBytes = static_cast<uint64_t>(mesh.Vertices.size()) *
                sizeof(Aether::Renderer::Vertex);
            vbDesc.Usage = Aether::RHI::RHIBufferUsage::Vertex;
            vbDesc.CPUAccessible = true;
            auto vb = Device->CreateBuffer(vbDesc);
            if (!vb) return {};
            void* vbMapped = vb->Map();
            if (!vbMapped) return {};
            std::memcpy(vbMapped, mesh.Vertices.data(), vbDesc.SizeInBytes);
            vb->Unmap();

            Aether::RHI::RHIBufferDesc ibDesc{};
            ibDesc.SizeInBytes = static_cast<uint64_t>(mesh.Indices.size()) * sizeof(uint32_t);
            ibDesc.Usage = Aether::RHI::RHIBufferUsage::Index;
            ibDesc.CPUAccessible = true;
            auto ib = Device->CreateBuffer(ibDesc);
            if (!ib) return {};
            void* ibMapped = ib->Map();
            if (!ibMapped) return {};
            std::memcpy(ibMapped, mesh.Indices.data(), ibDesc.SizeInBytes);
            ib->Unmap();

            list->SetVertexBuffer(0, *vb);
            list->SetIndexBuffer(*ib);
            list->DrawIndexed(static_cast<uint32_t>(mesh.Indices.size()));
            Transient.push_back(std::move(vb));
            Transient.push_back(std::move(ib));
        }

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
        Transient.clear();
        return rgba;
    }
};

double MeanAbsoluteError(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b)
{
    if (a.size() != b.size() || a.empty()) return 255.0;
    uint64_t sum = 0;
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        sum += static_cast<uint64_t>(std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])));
    }
    return static_cast<double>(sum) / static_cast<double>(a.size());
}

struct EditRebuildResult
{
    EnvironmentEditDocument Reloaded;
    std::vector<MeshData> Meshes;
};

EditRebuildResult SaveReloadAndBuild(
    const EnvironmentEditDocument& doc, const std::filesystem::path& path)
{
    std::string error;
    EXPECT_TRUE(doc.SaveToFile(path, error)) << error;
    EnvironmentEditDocument reloaded;
    EXPECT_TRUE(reloaded.LoadFromFile(path, error)) << error;

    Aether::World::TerrainHeightfield terrain(reloaded.Terrain);
    Aether::World::RoadSystem roads;
    roads.Initialize(&terrain);
    for (const auto& road : reloaded.Roads)
    {
        if (road.ControlPoints.size() >= 2u)
        {
            if (!roads.AddRoad(road.RoadId, reloaded.ExpandRoadControlPoints(road), road.Closed)) return {};
        }
    }
    roads.ActivateCell(100u, 0, 0);
    roads.ActivateCell(101u, 1, 0);
    roads.ActivateCell(102u, 0, 1);
    roads.ActivateCell(103u, 1, 1);
    roads.Update({ 64.0f, 0.0f, 64.0f });

    Aether::World::WaterConfig waterCfg;
    waterCfg.WaterLevel = reloaded.Config.WaterLevel;
    Aether::World::WaterSystem water;
    water.Initialize(&terrain, waterCfg);
    for (const auto& cell : reloaded.TouchedCells)
    {
        const uint32_t cellId = static_cast<uint32_t>(
            (cell.X + 512) * 4096 + (cell.Z + 512));
        water.ActivateCell(cellId, cell.X, cell.Z);
    }
    water.Update({ 64.0f, 0.0f, 64.0f }, 0.0f);
    auto meshes = EnvironmentPreview::BuildCpuMeshes(reloaded, nullptr, &roads, &water);
    return { std::move(reloaded), std::move(meshes) };
}

void ApplyBrush(EnvironmentToolset& tools, EnvironmentToolKind kind,
    float x, float z)
{
    ASSERT_TRUE(tools.BeginStroke(kind, x, z));
    tools.EndStroke();
}

std::filesystem::path TempPath(const char* name)
{
    return std::filesystem::temp_directory_path() / name;
}

} // namespace

TEST(Stage12EnvironmentEditorRenderTests, TerrainSculptAndPaintEditSaveReloadRenderMatch)
{
    auto doc = MakeDocument();
    EditorCommandStack stack;
    EnvironmentToolset tools(doc, stack);
    auto& brush = tools.GetBrushSettings();
    brush.Radius = 16.0f;
    brush.Falloff = Aether::Editor::BrushFalloff::Constant;
    brush.SculptMode = Aether::Editor::TerrainBrushMode::Raise;
    brush.Strength = 3.0f;
    ApplyBrush(tools, EnvironmentToolKind::TerrainSculpt, 48.0f, 48.0f);
    brush.SplatLayer = 2u;
    brush.Strength = 0.9f;
    ApplyBrush(tools, EnvironmentToolKind::TerrainPaint, 48.0f, 48.0f);

    EnvironmentRenderHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const auto before = harness.Render(EnvironmentPreview::BuildCpuMeshes(doc, nullptr, nullptr, nullptr));
    ASSERT_FALSE(before.empty());

    const auto result = SaveReloadAndBuild(doc, TempPath("EnvEditorTerrain.env.json"));
    const auto after = harness.Render(result.Meshes);
    harness.Shutdown();
    std::filesystem::remove(TempPath("EnvEditorTerrain.env.json"));

    EXPECT_EQ(before.size(), after.size());
    EXPECT_LT(MeanAbsoluteError(before, after), 0.001);
    EXPECT_GT(MeanAbsoluteError(before, std::vector<uint8_t>(before.size(), 0)), 1.0);

    // Disturbance detection: altering one sculpted height must change pixels.
    auto disturbed = result.Reloaded;
    disturbed.Terrain.QuantizedHeights[16u * 33u + 16u] = 65535u;
    EnvironmentRenderHarness verify;
    ASSERT_TRUE(verify.Initialize());
    const auto perturbed = verify.Render(
        EnvironmentPreview::BuildCpuMeshes(disturbed, nullptr, nullptr, nullptr));
    verify.Shutdown();
    EXPECT_GT(MeanAbsoluteError(after, perturbed), 0.01);
}

TEST(Stage12EnvironmentEditorRenderTests, VegetationBrushEditSaveReloadRenderMatch)
{
    auto doc = MakeDocument();
    EditorCommandStack stack;
    EnvironmentToolset tools(doc, stack);
    auto& brush = tools.GetBrushSettings();
    brush.Radius = 22.0f;
    brush.Falloff = Aether::Editor::BrushFalloff::Constant;
    brush.Strength = 1.0f;
    brush.SpeciesId = 1u;
    brush.VegMode = Aether::Editor::VegetationBrushMode::Add;
    ApplyBrush(tools, EnvironmentToolKind::Vegetation, 48.0f, 48.0f);

    EnvironmentRenderHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const auto before = harness.Render(EnvironmentPreview::BuildCpuMeshes(doc, nullptr, nullptr, nullptr));
    ASSERT_FALSE(before.empty());
    const auto result = SaveReloadAndBuild(doc, TempPath("EnvEditorVegetation.env.json"));
    const auto after = harness.Render(result.Meshes);
    harness.Shutdown();
    std::filesystem::remove(TempPath("EnvEditorVegetation.env.json"));

    EXPECT_LT(MeanAbsoluteError(before, after), 0.001);
    EXPECT_GT(MeanAbsoluteError(before, std::vector<uint8_t>(before.size(), 0)), 1.0);

    auto disturbed = result.Reloaded;
    const uint32_t res = disturbed.DensityMap.GetResolution();
    for (uint32_t dz = 0u; dz < 8u; ++dz)
    {
        for (uint32_t dx = 0u; dx < 8u; ++dx)
        {
            disturbed.DensityMap.Set(res / 2u - 4u + dx, res / 2u - 4u + dz, 0.0f);
        }
    }
    EnvironmentRenderHarness verify;
    ASSERT_TRUE(verify.Initialize());
    const auto perturbed = verify.Render(
        EnvironmentPreview::BuildCpuMeshes(disturbed, nullptr, nullptr, nullptr));
    verify.Shutdown();
    EXPECT_GT(MeanAbsoluteError(after, perturbed), 0.01);
}

TEST(Stage12EnvironmentEditorRenderTests, RoadSplineEditSaveReloadRenderMatch)
{
    auto doc = MakeDocument();
    EditorCommandStack stack;
    EnvironmentToolset tools(doc, stack);
    tools.GetBrushSettings().RoadId = 3u;
    ASSERT_TRUE(tools.AddRoadControlPoint({ 16.0f, 0.0f, 24.0f }));
    ASSERT_TRUE(tools.AddRoadControlPoint({ 48.0f, 0.0f, 40.0f }));
    ASSERT_TRUE(tools.AddRoadControlPoint({ 96.0f, 0.0f, 96.0f }));
    ASSERT_TRUE(tools.SetRoadTangent(1u, { 1.0f, 0.0f, 0.4f }, 10.0f));

    EnvironmentRenderHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const auto resultBefore = SaveReloadAndBuild(doc, TempPath("EnvEditorRoadBefore.env.json"));
    const auto before = harness.Render(resultBefore.Meshes);
    const auto result = SaveReloadAndBuild(doc, TempPath("EnvEditorRoad.env.json"));
    const auto after = harness.Render(result.Meshes);
    harness.Shutdown();
    std::filesystem::remove(TempPath("EnvEditorRoadBefore.env.json"));
    std::filesystem::remove(TempPath("EnvEditorRoad.env.json"));

    EXPECT_LT(MeanAbsoluteError(before, after), 0.001);
    EXPECT_GT(MeanAbsoluteError(before, std::vector<uint8_t>(before.size(), 0)), 1.0);

    auto disturbed = result.Reloaded;
    disturbed.FindRoad(3u)->ControlPoints[1u].Position.X += 12.0f;
    Aether::World::TerrainHeightfield terrain(disturbed.Terrain);
    Aether::World::RoadSystem roads;
    roads.Initialize(&terrain);
    roads.AddRoad(3u, disturbed.ExpandRoadControlPoints(*disturbed.FindRoad(3u)), false);
    roads.ActivateCell(100u, 0, 0);
    roads.ActivateCell(101u, 1, 0);
    roads.ActivateCell(102u, 0, 1);
    roads.ActivateCell(103u, 1, 1);
    roads.Update({ 64.0f, 0.0f, 64.0f });
    EnvironmentRenderHarness verify;
    ASSERT_TRUE(verify.Initialize());
    const auto perturbed = verify.Render(
        EnvironmentPreview::BuildCpuMeshes(disturbed, nullptr, &roads, nullptr));
    verify.Shutdown();
    EXPECT_GT(MeanAbsoluteError(after, perturbed), 0.01);
}

TEST(Stage12EnvironmentEditorRenderTests, WaterPlacementEditSaveReloadRenderMatch)
{
    auto doc = MakeDocument();
    EditorCommandStack stack;
    EnvironmentToolset tools(doc, stack);
    ASSERT_TRUE(tools.PlaceWater({ 48.0f, -1.0f, 48.0f }, 28.0f, -1.0f));

    EnvironmentRenderHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const auto before = harness.Render(
        SaveReloadAndBuild(doc, TempPath("EnvEditorWaterBefore.env.json")).Meshes);
    const auto result = SaveReloadAndBuild(doc, TempPath("EnvEditorWater.env.json"));
    const auto after = harness.Render(result.Meshes);
    harness.Shutdown();
    std::filesystem::remove(TempPath("EnvEditorWaterBefore.env.json"));
    std::filesystem::remove(TempPath("EnvEditorWater.env.json"));

    EXPECT_LT(MeanAbsoluteError(before, after), 0.001);
    EXPECT_GT(MeanAbsoluteError(before, std::vector<uint8_t>(before.size(), 0)), 1.0);

    auto disturbed = result.Reloaded;
    disturbed.Waters[0].Radius = 10.0f;
    Aether::World::TerrainHeightfield terrain(disturbed.Terrain);
    Aether::World::WaterConfig cfg;
    cfg.WaterLevel = disturbed.Config.WaterLevel;
    Aether::World::WaterSystem water;
    water.Initialize(&terrain, cfg);
    for (const auto& cell : disturbed.TouchedCells)
    {
        const uint32_t cellId = static_cast<uint32_t>(
            (cell.X + 512) * 4096 + (cell.Z + 512));
        water.ActivateCell(cellId, cell.X, cell.Z);
    }
    water.Update({ 64.0f, 0.0f, 64.0f }, 0.0f);
    EnvironmentRenderHarness verify;
    ASSERT_TRUE(verify.Initialize());
    const auto perturbed = verify.Render(
        EnvironmentPreview::BuildCpuMeshes(disturbed, nullptr, nullptr, &water));
    verify.Shutdown();
    EXPECT_GT(MeanAbsoluteError(after, perturbed), 0.01);
}

TEST(Stage12EnvironmentEditorRenderTests, EndToEndCreatePaintScatterRoadWaterActorsPlayStopReload)
{
    auto doc = MakeDocument();
    EditorCommandStack stack;
    EnvironmentToolset tools(doc, stack);
    SceneWorld world;
    tools.SetWorld(&world);
    auto& brush = tools.GetBrushSettings();
    brush.Radius = 16.0f;
    brush.Falloff = Aether::Editor::BrushFalloff::Constant;
    brush.Strength = 2.0f;
    brush.SculptMode = Aether::Editor::TerrainBrushMode::Raise;
    ApplyBrush(tools, EnvironmentToolKind::TerrainSculpt, 40.0f, 40.0f);
    brush.SplatLayer = 3u;
    brush.Strength = 0.85f;
    ApplyBrush(tools, EnvironmentToolKind::TerrainPaint, 40.0f, 40.0f);
    brush.SpeciesId = 2u;
    brush.Strength = 1.0f;
    ApplyBrush(tools, EnvironmentToolKind::Vegetation, 72.0f, 48.0f);
    tools.GetBrushSettings().RoadId = 5u;
    ASSERT_TRUE(tools.AddRoadControlPoint({ 12.0f, 0.0f, 88.0f }));
    ASSERT_TRUE(tools.AddRoadControlPoint({ 64.0f, 0.0f, 88.0f }));
    ASSERT_TRUE(tools.PlaceWater({ 96.0f, -1.2f, 24.0f }, 24.0f, -1.2f));
    ASSERT_TRUE(tools.PlaceActor("Hero", { 24.0f, 0.0f, 24.0f }, false, ""));
    ASSERT_TRUE(tools.PlaceActor("Merchant", { 96.0f, 0.0f, 96.0f }, true, "merchant_trade"));

    const auto scenePath = TempPath("EnvEditorEndToEnd.scene.json");
    const auto envPath = TempPath("EnvEditorEndToEnd.env.json");
    std::string error;
    ASSERT_TRUE(Aether::Scene::Serialization::SceneSerializer::SaveToFile(
        world, nullptr, "EndToEnd", scenePath, error)) << error;
    ASSERT_TRUE(doc.SaveToFile(envPath, error)) << error;

    const auto resultBefore = SaveReloadAndBuild(doc, envPath);
    EnvironmentRenderHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const auto before = harness.Render(resultBefore.Meshes);

    // Play/Stop must not mutate saved editing state even if simulation moves actors.
    tools.EnterPlay();
    const auto hero = world.FindEntityByName("Hero");
    ASSERT_TRUE(hero.IsValid());
    world.GetComponent<Aether::Scene::TransformComponent>(hero.GetId())->Position.X = 111.0f;
    doc.Terrain.QuantizedHeights[0] = 42u;
    tools.ExitPlay();
    EXPECT_FLOAT_EQ(world.GetComponent<Aether::Scene::TransformComponent>(hero.GetId())
        ->Position.X, 24.0f);

    SceneWorld reloadedWorld;
    ASSERT_TRUE(Aether::Scene::Serialization::SceneSerializer::LoadFromFile(
        reloadedWorld, nullptr, scenePath, error)) << error;
    EnvironmentEditDocument reloadedDoc;
    ASSERT_TRUE(reloadedDoc.LoadFromFile(envPath, error)) << error;
    reloadedDoc.SyncFromWorld(reloadedWorld);
    const auto after = harness.Render(
        SaveReloadAndBuild(reloadedDoc, envPath).Meshes);
    harness.Shutdown();
    std::filesystem::remove(scenePath);
    std::filesystem::remove(envPath);

    EXPECT_LT(MeanAbsoluteError(before, after), 0.001);
    EXPECT_EQ(reloadedDoc.Roads.size(), 1u);
    EXPECT_EQ(reloadedDoc.Waters.size(), 1u);
    EXPECT_EQ(reloadedDoc.Actors.size(), 2u);
    EXPECT_TRUE(reloadedWorld.FindEntityByName("Hero").IsValid());
}
