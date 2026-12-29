#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "Editor/Tools/EnvironmentBrush.h"
#include "Editor/Tools/EnvironmentEditDocument.h"
#include "Editor/Tools/EnvironmentToolset.h"
#include "Editor/Tools/Rendering/EnvironmentPreview.h"
#include "Editor/UI/EditorCommandStack.h"
#include "Gameplay/Navigation/NavigationSystem.h"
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
#include "Resource/Baking/BakedArtifactFormat.h"
#include "Resource/Baking/BakedChecksum.h"
#include "Resource/Baking/BakedManifest.h"
#include "Resource/Baking/BakedWorldLoader.h"
#include "Tools/AssetCompiler/AssetCompiler.h"
#include "Tools/WorldBaker/EnvironmentSourceAdapter.h"
#include "Tools/WorldBaker/WorldBaker.h"
#include "World/Spline/RoadSystem.h"
#include "World/Terrain/TerrainHeightfield.h"

namespace
{

namespace fs = std::filesystem;
using namespace Aether;
using Aether::Editor::EditorCommandStack;
using Aether::Editor::EnvironmentBrushSettings;
using Aether::Editor::EnvironmentEditDocument;
using Aether::Editor::EnvironmentPreview;
using Aether::Editor::EnvironmentToolKind;
using Aether::Editor::EnvironmentToolset;
using Aether::RHI::RHIFormat;
using Aether::RHI::RHIResourceState;
using Aether::Renderer::MeshData;
using Aether::Renderer::ShaderCompiler;
using Resource::Baking::BakedArtifact;
using Resource::Baking::BakedManifest;
using Resource::Baking::BakedWorldLoader;
using SceneWorld = Aether::Scene::World;

constexpr uint32_t kWidth = 240u;
constexpr uint32_t kHeight = 180u;
constexpr uint32_t kRowPitch = 1024u;

constexpr std::array<float, 16> kViewProj = {
    2.0f / 128.0f, 0.0f,  0.0f,        0.0f,
    0.0f,          0.0f, -1.0f / 24.0f, 0.0f,
    0.0f,         -2.0f / 128.0f, 0.0f, 0.0f,
    -1.0f,         1.0f,  0.5f,        1.0f
};

fs::path TestDir(const char* name)
{
    fs::path dir = fs::temp_directory_path() / "AetherStage12BakingIntegration" / name;
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

EnvironmentEditDocument MakeEditedDocument()
{
    EnvironmentEditDocument::Settings cfg;
    cfg.TerrainResolution = 33u;
    cfg.TerrainWorldSize = 128.0f;
    cfg.DensityResolution = 33u;
    cfg.DensityWorldSize = 128.0f;
    cfg.CellSize = 64.0f;
    EnvironmentEditDocument doc;
    doc.Initialize(cfg);

    EditorCommandStack stack;
    EnvironmentToolset tools(doc, stack);
    auto& brush = tools.GetBrushSettings();
    brush.Radius = 16.0f;
    brush.Falloff = Aether::Editor::BrushFalloff::Constant;
    brush.SculptMode = Aether::Editor::TerrainBrushMode::Raise;
    brush.Strength = 3.0f;
    EXPECT_TRUE(tools.BeginStroke(EnvironmentToolKind::TerrainSculpt, 48.0f, 48.0f));
    tools.EndStroke();
    brush.SplatLayer = 2u;
    brush.Strength = 0.9f;
    EXPECT_TRUE(tools.BeginStroke(EnvironmentToolKind::TerrainPaint, 48.0f, 48.0f));
    tools.EndStroke();
    brush.Strength = 0.8f;
    EXPECT_TRUE(tools.BeginStroke(EnvironmentToolKind::Vegetation, 96.0f, 48.0f));
    tools.EndStroke();
    return doc;
}

std::vector<MeshData> BuildSourceMeshes(const EnvironmentEditDocument& doc,
    World::RoadSystem& roads)
{
    World::TerrainHeightfield terrain(doc.Terrain);
    roads.Initialize(&terrain, World::RoadConfig{});
    for (const auto& road : doc.Roads)
    {
        if (road.ControlPoints.size() < 2u) continue;
        if (!roads.AddRoad(road.RoadId, doc.ExpandRoadControlPoints(road), road.Closed))
        {
            return {};
        }
    }
    roads.ActivateCell(100u, 0, 0);
    roads.ActivateCell(101u, 1, 0);
    roads.ActivateCell(102u, 0, 1);
    roads.ActivateCell(103u, 1, 1);
    roads.Update({ 64.0f, 0.0f, 64.0f });
    return EnvironmentPreview::BuildCpuMeshes(doc, nullptr, &roads, nullptr);
}

EnvironmentEditDocument HydrateDocument(const EnvironmentEditDocument& source,
    const Resource::Baking::BakedWorldSnapshot& snapshot)
{
    EnvironmentEditDocument baked = source;
    baked.Config = source.Config;
    baked.Terrain = snapshot.Terrain;
    baked.DensityMap = snapshot.DensityMap;
    baked.SpeciesIds = snapshot.SpeciesIds;
    baked.Species = source.Species;
    baked.Roads.clear();
    baked.Waters = source.Waters;
    baked.Actors = source.Actors;
    baked.TouchedCells = source.TouchedCells;

    // Rebuild editable road control points from the baked expanded Catmull-Rom
    // points (zero tangent length means verbatim pass-through).
    for (const auto& cell : snapshot.Artifact.Cells)
    {
        for (const auto& road : cell.Roads.Roads)
        {
            if (std::any_of(baked.Roads.begin(), baked.Roads.end(),
                [id = road.RoadId](const auto& existing)
                {
                    return existing.RoadId == id;
                }))
            {
                continue;
            }
            Aether::Editor::RoadEditData edit;
            edit.RoadId = road.RoadId;
            edit.Closed = road.Closed;
            for (const auto& cp : road.ControlPoints)
            {
                Aether::Editor::RoadControlPointEdit point;
                point.Position = cp.Position;
                point.Width = cp.Width;
                point.ShoulderWidth = cp.ShoulderWidth;
                point.BankAngle = cp.BankAngle;
                point.SurfaceType = cp.SurfaceType;
                point.TangentLength = 0.0f;
                edit.ControlPoints.push_back(point);
            }
            baked.Roads.push_back(std::move(edit));
        }
    }
    return baked;
}

double MeanAbsoluteError(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b)
{
    if (a.size() != b.size() || a.empty()) return 255.0;
    uint64_t sum = 0u;
    for (std::size_t i = 0u; i < a.size(); ++i)
    {
        sum += static_cast<uint64_t>(std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])));
    }
    return static_cast<double>(sum) / static_cast<double>(a.size());
}

#ifdef AETHER_ENV_EDITOR_PROBE_SHADER_PATH
struct BakingRenderHarness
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
        if (!Window.Initialize(L"AetherEngine OW-020 Baking Regression", kWidth, kHeight))
        {
            return false;
        }
        Device = Aether::RHI::RHICreateDevice(Aether::RHI::RHIBackend::D3D12);
        if (!Device) return false;
        Queue = Device->CreateCommandQueue(Aether::RHI::RHICommandQueueType::Direct);
        Fence = Device->CreateFence();
        if (!Queue || !Fence || !Compiler.Initialize()) return false;
        const auto vs = Compiler.CompileFile(
            AETHER_ENV_EDITOR_PROBE_SHADER_PATH, "VSMain", "vs_6_0");
        const auto ps = Compiler.CompileFile(
            AETHER_ENV_EDITOR_PROBE_SHADER_PATH, "PSMain", "ps_6_0");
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
        for (uint32_t row = 0u; row < kHeight; ++row)
        {
            std::memcpy(rgba.data() + static_cast<std::size_t>(row) * kWidth * 4u,
                mapped + static_cast<std::size_t>(row) * kRowPitch, kWidth * 4u);
        }
        Readback->Unmap();
        Transient.clear();
        return rgba;
    }
};
#endif

} // namespace

TEST(Stage12BakingIntegrationTests, BakedArtifactLoadsIntoRuntimeAndRendersIdentically)
{
    auto doc = MakeEditedDocument();
    const fs::path dir = TestDir("render");
    const fs::path documentPath = dir / "Environment.json";
    std::string error;
    ASSERT_TRUE(doc.SaveToFile(documentPath, error)) << error;

    Tools::CompileOptions options;
    options.SourcePath = documentPath;
    options.OutputDirectory = dir / "Baked";
    Tools::CompileResult result;
    ASSERT_TRUE(Tools::AssetCompiler::Compile(options, result, error)) << error;
    EXPECT_TRUE(result.Verified);
    ASSERT_TRUE(BakedArtifact::VerifyFile(result.ArtifactPath, error)) << error;

    Resource::Baking::BakedWorldSnapshot snapshot;
    ASSERT_TRUE(BakedWorldLoader::LoadFromFile(result.ArtifactPath, snapshot, error))
        << error;
    ASSERT_TRUE(snapshot.HasTerrain);
    ASSERT_TRUE(snapshot.HasVegetation);
    EXPECT_FALSE(snapshot.NavTiles.empty());
    for (float x = 0.0f; x <= 128.0f; x += 8.0f)
    {
        for (float z = 0.0f; z <= 128.0f; z += 8.0f)
        {
            EXPECT_NEAR(snapshot.Terrain.HeightAt(x, z),
                doc.Terrain.HeightAt(x, z), 1e-4f);
        }
    }

    World::TerrainHeightfield terrain(snapshot.Terrain);
    World::RoadSystem bakedRoads;
    ASSERT_TRUE(BakedWorldLoader::HydrateRoads(
        snapshot.Artifact, bakedRoads, &terrain, error)) << error;
    bakedRoads.ActivateCell(100u, 0, 0);
    bakedRoads.ActivateCell(101u, 1, 0);
    bakedRoads.ActivateCell(102u, 0, 1);
    bakedRoads.ActivateCell(103u, 1, 1);
    bakedRoads.Update({ 64.0f, 0.0f, 64.0f });

    Gameplay::NavigationSystem nav;
    ASSERT_TRUE(nav.Initialize(snapshot.Artifact.NavConfig, &terrain, &bakedRoads));
    ASSERT_TRUE(BakedWorldLoader::HydrateNavigation(snapshot.Artifact, nav, error))
        << error;
    EXPECT_GT(nav.GetStats().LoadedTileCount, 0u);
    nav.Shutdown();

    World::RoadSystem sourceRoads;
    const auto sourceMeshes = BuildSourceMeshes(doc, sourceRoads);
    auto bakedDoc = HydrateDocument(doc, snapshot);
    const auto bakedMeshes = EnvironmentPreview::BuildCpuMeshes(
        bakedDoc, nullptr, &bakedRoads, nullptr);
    ASSERT_FALSE(sourceMeshes.empty());
    ASSERT_EQ(sourceMeshes.size(), bakedMeshes.size());

#ifdef AETHER_ENV_EDITOR_PROBE_SHADER_PATH
    BakingRenderHarness harness;
    ASSERT_TRUE(harness.Initialize());
    const auto sourceImage = harness.Render(sourceMeshes);
    const auto bakedImage = harness.Render(bakedMeshes);
    harness.Shutdown();
    ASSERT_FALSE(sourceImage.empty());
    ASSERT_EQ(sourceImage.size(), bakedImage.size());
    EXPECT_LT(MeanAbsoluteError(sourceImage, bakedImage), 0.001);
    EXPECT_GT(MeanAbsoluteError(sourceImage, std::vector<uint8_t>(sourceImage.size(), 0u)),
        1.0);
#endif
    bakedRoads.Shutdown();
    sourceRoads.Shutdown();
}

TEST(Stage12BakingIntegrationTests, PackageManifestContainsVerifiedBakedArtifact)
{
    using Json = Scene::Serialization::JsonValue;
    const fs::path dir = TestDir("package");
    const fs::path bakedDir = dir / "Baked";
    fs::create_directories(bakedDir);

    auto doc = MakeEditedDocument();
    const fs::path documentPath = dir / "Environment.json";
    std::string error;
    ASSERT_TRUE(doc.SaveToFile(documentPath, error)) << error;
    Tools::CompileOptions options;
    options.SourcePath = documentPath;
    options.OutputDirectory = bakedDir;
    options.Incremental = true;
    Tools::CompileResult result;
    ASSERT_TRUE(Tools::AssetCompiler::Compile(options, result, error)) << error;

    BakedManifest bakedManifest;
    ASSERT_TRUE(bakedManifest.LoadFromFile(
        bakedDir / BakedManifest::kFileName, error)) << error;
    ASSERT_TRUE(bakedManifest.Verify(bakedDir, error)) << error;

    const fs::path dummyExe = dir / "AetherRuntime.exe";
    const fs::path dummyProject = dir / "GameProject.json";
    {
        std::ofstream(dummyExe, std::ios::binary) << "runtime";
        std::ofstream(dummyProject, std::ios::binary) << "{}";
    }
    Json package = Json::Object();
    Json files = Json::Array();
    uint64_t packageBytes = 0u;
    for (const auto& path : { dummyExe, dummyProject, result.ArtifactPath })
    {
        uint64_t bytes = 0u, hash = 0u;
        ASSERT_TRUE(BakedManifest::HashFile(path, bytes, hash));
        packageBytes += bytes;
        Json item = Json::Object();
        item["path"] = Json(fs::relative(path, dir).generic_string());
        item["bytes"] = Json(static_cast<double>(bytes));
        item["hash"] = Json(Resource::Baking::HashToHex(hash));
        files.PushBack(std::move(item));
    }
    package["files"] = std::move(files);
    package["fileCount"] = Json(3.0);
    package["totalBytes"] = Json(static_cast<double>(packageBytes));

    // Packaged manifests use paths relative to the package root, whereas the
    // on-disk baked_manifest.json uses paths relative to the Baked/ directory.
    BakedManifest packageBaked = bakedManifest;
    packageBaked.ArtifactPath =
        (fs::path("Baked") / bakedManifest.ArtifactPath).generic_string();
    for (auto& entry : packageBaked.Files)
    {
        entry.Path = (fs::path("Baked") / entry.Path).generic_string();
    }
    ASSERT_TRUE(Resource::Baking::MergeBakedIntoPackageManifest(
        package, packageBaked, dir, error)) << error;
    const Json* bakedNode = package.Find("baked");
    ASSERT_NE(bakedNode, nullptr);
    EXPECT_TRUE(bakedNode->Find("verified")->AsBool());
    EXPECT_EQ(bakedNode->Find("artifactPath")->AsString(), "Baked/World.bake");
    EXPECT_EQ(bakedNode->Find("sourceHash")->AsString(),
        Resource::Baking::HashToHex(result.SourceHash));
    EXPECT_TRUE(Resource::Baking::VerifyPackageBakedSection(package, dir, error))
        << error;

    // Verify every package manifest entry via FNV-1a, matching GamePackager.
    const Json* filesNode = package.Find("files");
    ASSERT_NE(filesNode, nullptr);
    bool foundBaked = false;
    for (const auto& item : filesNode->GetArray())
    {
        const std::string relative = item.Find("path")->AsString();
        uint64_t bytes = 0u, hash = 0u;
        ASSERT_TRUE(BakedManifest::HashFile(dir / relative, bytes, hash));
        EXPECT_EQ(bytes, item.Find("bytes")->AsUInt());
        EXPECT_EQ(Resource::Baking::HashToHex(hash), item.Find("hash")->AsString());
        if (relative == "Baked/World.bake")
        {
            foundBaked = true;
            EXPECT_EQ(item.Find("kind")->AsString(), BakedManifest::kArtifactKind);
        }
    }
    EXPECT_TRUE(foundBaked);

    std::vector<uint8_t> tampered;
    {
        std::ifstream file(result.ArtifactPath, std::ios::binary);
        tampered.assign(std::istreambuf_iterator<char>(file),
                        std::istreambuf_iterator<char>());
    }
    ASSERT_FALSE(tampered.empty());
    tampered.back() ^= 0x01u;
    {
        std::ofstream file(result.ArtifactPath, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char*>(tampered.data()),
            static_cast<std::streamsize>(tampered.size()));
    }
    EXPECT_FALSE(Resource::Baking::VerifyPackageBakedSection(package, dir, error));
}
