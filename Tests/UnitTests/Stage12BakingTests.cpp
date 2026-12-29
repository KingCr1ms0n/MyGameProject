#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "Editor/Tools/EnvironmentEditDocument.h"
#include "Gameplay/Navigation/NavigationSystem.h"
#include "Resource/Baking/BakedArtifactFormat.h"
#include "Resource/Baking/BakedChecksum.h"
#include "Resource/Baking/BakedManifest.h"
#include "Resource/Baking/BakedWorldLoader.h"
#include "Tools/AssetCompiler/AssetCompiler.h"
#include "Tools/WorldBaker/WorldBaker.h"
#include "World/Spline/RoadSystem.h"
#include "World/Terrain/TerrainHeightfield.h"

namespace
{

namespace fs = std::filesystem;
using namespace Aether;
using Resource::Baking::BakedArtifact;
using Resource::Baking::BakedManifest;
using Resource::Baking::BakedWorldLoader;
using Resource::Baking::CheckArtifactVersion;
using Resource::Baking::VersionStatus;
using Tools::BakeOptions;
using Tools::BakeSourceCell;
using Tools::BakeSourceSet;
using Tools::BakeStats;
using Tools::WorldBaker;

fs::path TestDir(const char* name)
{
    fs::path dir = fs::temp_directory_path() / "AetherStage12BakingTests" / name;
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

std::vector<uint8_t> ReadBytes(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
}

std::pair<uint32_t, uint32_t> GridRange(float lo, float hi, float spacing, uint32_t res)
{
    const uint32_t a = static_cast<uint32_t>(std::clamp(
        std::ceil(lo / spacing), 0.0f, static_cast<float>(res - 1u)));
    const uint32_t b = static_cast<uint32_t>(std::clamp(
        std::floor(hi / spacing), 0.0f, static_cast<float>(res - 1u)));
    return a <= b ? std::make_pair(a, b) : std::make_pair(0u, 0u);
}

BakeSourceCell MakeCellPatch(const BakeSourceSet& global,
    World::CellCoord coord, uint32_t roadId = 0u)
{
    BakeSourceCell cell;
    cell.Coord = coord;
    const float x0 = static_cast<float>(coord.X) * global.CellSize;
    const float z0 = static_cast<float>(coord.Z) * global.CellSize;
    const float x1 = x0 + global.CellSize;
    const float z1 = z0 + global.CellSize;

    if (global.Terrain.IsValid())
    {
        const float spacing = global.Terrain.Spacing();
        const auto [gx0, gx1] = GridRange(x0 - global.Terrain.Origin.X,
            x1 - global.Terrain.Origin.X, spacing, global.Terrain.Resolution);
        const auto [gz0, gz1] = GridRange(z0 - global.Terrain.Origin.Z,
            z1 - global.Terrain.Origin.Z, spacing, global.Terrain.Resolution);
        cell.TerrainX0 = gx0;
        cell.TerrainZ0 = gz0;
        cell.TerrainWidth = gx1 - gx0 + 1u;
        cell.TerrainHeight = gz1 - gz0 + 1u;
        for (uint32_t z = gz0; z <= gz1; ++z)
        {
            for (uint32_t x = gx0; x <= gx1; ++x)
            {
                const std::size_t i = static_cast<std::size_t>(z) * global.Terrain.Resolution + x;
                cell.TerrainHeights.push_back(global.Terrain.QuantizedHeights[i]);
                for (uint32_t l = 0u; l < Scene::TerrainComponent::kLayerCount; ++l)
                {
                    cell.TerrainSplat.push_back(
                        global.Terrain.SplatWeights[i * Scene::TerrainComponent::kLayerCount + l]);
                }
            }
        }
    }
    if (global.DensityMap.IsValid())
    {
        const uint32_t res = global.DensityMap.GetResolution();
        const float spacing = global.DensityMap.GetWorldSize() / static_cast<float>(res - 1u);
        const auto [dx0, dx1] = GridRange(x0, x1, spacing, res);
        const auto [dz0, dz1] = GridRange(z0, z1, spacing, res);
        cell.DensityX0 = dx0;
        cell.DensityZ0 = dz0;
        cell.DensityWidth = dx1 - dx0 + 1u;
        cell.DensityHeight = dz1 - dz0 + 1u;
        for (uint32_t z = dz0; z <= dz1; ++z)
        {
            for (uint32_t x = dx0; x <= dx1; ++x)
            {
                const std::size_t i = static_cast<std::size_t>(z) * res + x;
                cell.DensityValues.push_back(global.DensityMap.At(x, z));
                cell.DensitySpecies.push_back(
                    i < global.SpeciesIds.size() ? global.SpeciesIds[i] : 0u);
            }
        }
    }
    if (roadId != 0u) cell.RoadIds.push_back(roadId);
    return cell;
}

BakeSourceSet MakeSourceSet()
{
    BakeSourceSet sources;
    sources.CellSize = 64.0f;
    sources.Terrain.GenerateProcedural(65u, 128.0f, 6.0f);
    EXPECT_TRUE(sources.DensityMap.Initialize(
        33u, 128.0f, World::VegetationBiome::Forest, 1337u));
    const std::size_t densityCount = 33u * 33u;
    sources.SpeciesIds.assign(densityCount, 1u);
    for (uint32_t z = 0u; z < 33u; ++z)
    {
        for (uint32_t x = 0u; x < 33u; ++x)
        {
            sources.DensityMap.Set(x, z,
                0.25f + 0.5f * (static_cast<float>((x + z) % 9u) / 8.0f));
        }
    }
    sources.RoadConfig.CellSize = 64.0f;
    sources.NavConfig.CellSize = 64.0f;
    sources.BakeNavMesh = true;

    Tools::BakeRoadSource road;
    road.RoadId = 7u;
    road.Closed = false;
    road.ControlPoints = {
        { { 8.0f, 0.0f, 32.0f }, 5.0f, 1.0f, 0.0f, 0.0f },
        { { 64.0f, 0.0f, 36.0f }, 5.0f, 1.0f, 0.0f, 0.0f },
        { { 120.0f, 0.0f, 40.0f }, 5.0f, 1.0f, 0.0f, 0.0f }
    };
    sources.Roads.push_back(std::move(road));
    sources.Cells.push_back(MakeCellPatch(sources, { 0, 0 }, 7u));
    sources.Cells.push_back(MakeCellPatch(sources, { 1, 0 }, 7u));
    sources.Cells.push_back(MakeCellPatch(sources, { 0, 1 }, 0u));
    sources.Cells.push_back(MakeCellPatch(sources, { 1, 1 }, 0u));
    return sources;
}

} // namespace

TEST(Stage12BakingTests, DeterministicArtifactEncoding)
{
    const BakeSourceSet sources = MakeSourceSet();
    BakedArtifact first, second;
    BakeStats firstStats, secondStats;
    std::string error;
    ASSERT_TRUE(WorldBaker::Bake(sources, first, firstStats, error)) << error;
    ASSERT_TRUE(WorldBaker::Bake(sources, second, secondStats, error)) << error;

    EXPECT_EQ(firstStats.SourceHash, secondStats.SourceHash);
    ASSERT_EQ(first.Cells.size(), 4u);
    EXPECT_EQ(first.Cells[0].Coord, (World::CellCoord{ 0, 0 }));
    EXPECT_EQ(first.Cells[1].Coord, (World::CellCoord{ 1, 0 }));
    EXPECT_EQ(first.Cells[2].Coord, (World::CellCoord{ 0, 1 }));
    EXPECT_EQ(first.Cells[3].Coord, (World::CellCoord{ 1, 1 }));
    EXPECT_TRUE(first.Cells[0].HasTerrain);
    EXPECT_TRUE(first.Cells[0].HasVegetation);
    EXPECT_TRUE(first.Cells[0].HasRoads);
    EXPECT_TRUE(first.Cells[0].HasNavMesh);
    EXPECT_FALSE(first.Cells[0].NavTiles.empty());

    std::vector<uint8_t> a, b;
    ASSERT_TRUE(first.Encode(a));
    ASSERT_TRUE(second.Encode(b));
    EXPECT_EQ(a, b);
    EXPECT_GT(a.size(), Resource::Baking::kBakedArtifactHeaderSize);
}

TEST(Stage12BakingTests, VersionCompatibility)
{
    const BakeSourceSet sources = MakeSourceSet();
    BakedArtifact artifact;
    BakeStats stats;
    std::string error;
    ASSERT_TRUE(WorldBaker::Bake(sources, artifact, stats, error)) << error;
    std::vector<uint8_t> bytes;
    ASSERT_TRUE(artifact.Encode(bytes));
    EXPECT_EQ(CheckArtifactVersion(bytes), VersionStatus::Compatible);

    BakedArtifact decoded;
    ASSERT_TRUE(BakedArtifact::Decode(bytes, decoded, error)) << error;
    EXPECT_EQ(decoded.Version, Resource::Baking::kBakedArtifactVersion);
    EXPECT_EQ(decoded.SourceHash, stats.SourceHash);
    EXPECT_EQ(decoded.Cells.size(), artifact.Cells.size());
    EXPECT_FLOAT_EQ(decoded.NavConfig.VoxelSize, artifact.NavConfig.VoxelSize);
    EXPECT_FLOAT_EQ(decoded.RoadConfig.StationSpacing, artifact.RoadConfig.StationSpacing);

    bytes[8] = static_cast<uint8_t>(Resource::Baking::kBakedArtifactVersion + 1u);
    EXPECT_EQ(CheckArtifactVersion(bytes), VersionStatus::TooNew);
    EXPECT_FALSE(BakedArtifact::Decode(bytes, decoded, error));
    EXPECT_NE(error.find("too-new"), std::string::npos);

    bytes[0] = 'X';
    EXPECT_EQ(CheckArtifactVersion(bytes), VersionStatus::InvalidMagic);
    EXPECT_EQ(CheckArtifactVersion(std::span<const uint8_t>(bytes.data(), 8u)),
        VersionStatus::InvalidHeader);
}

TEST(Stage12BakingTests, ChecksumDetection)
{
    const fs::path dir = TestDir("checksum");
    const BakeSourceSet sources = MakeSourceSet();
    BakedArtifact artifact;
    BakeStats stats;
    std::string error;
    ASSERT_TRUE(WorldBaker::Bake(sources, artifact, stats, error)) << error;
    const fs::path path = dir / "World.bake";
    ASSERT_TRUE(artifact.EncodeToFile(path));
    EXPECT_TRUE(BakedArtifact::VerifyFile(path, error)) << error;

    std::vector<uint8_t> bytes = ReadBytes(path);
    bytes.back() ^= 0x01u;
    const fs::path corrupted = dir / "CorruptPayload.bake";
    {
        std::ofstream out(corrupted, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    EXPECT_FALSE(BakedArtifact::VerifyFile(corrupted, error));
    EXPECT_NE(error.find("checksum"), std::string::npos);

    bytes = ReadBytes(path);
    bytes[Resource::Baking::kBakedArtifactHeaderChecksumOffset] ^= 0x80u;
    const fs::path badHeader = dir / "CorruptHeader.bake";
    {
        std::ofstream out(badHeader, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    EXPECT_FALSE(BakedArtifact::VerifyFile(badHeader, error));
    EXPECT_NE(error.find("header checksum"), std::string::npos);
}

TEST(Stage12BakingTests, IncrementalBakeReusesUnchangedCells)
{
    BakeSourceSet sources = MakeSourceSet();
    BakedArtifact initial, incremental, full;
    BakeStats initialStats, incrementalStats, fullStats;
    std::string error;
    ASSERT_TRUE(WorldBaker::Bake(sources, initial, initialStats, error)) << error;
    const fs::path dir = TestDir("incremental");
    const fs::path previous = dir / "Previous.bake";
    ASSERT_TRUE(initial.EncodeToFile(previous));

    sources.Cells[1].TerrainHeights[10] =
        static_cast<uint16_t>(sources.Cells[1].TerrainHeights[10] ^ 0x1234u);
    BakeOptions options;
    options.Incremental = true;
    options.PreviousArtifact = previous;
    ASSERT_TRUE(WorldBaker::Bake(sources, incremental, incrementalStats, error, options))
        << error;
    ASSERT_TRUE(WorldBaker::Bake(sources, full, fullStats, error)) << error;

    EXPECT_EQ(incrementalStats.TotalCells, 4u);
    EXPECT_EQ(incrementalStats.BakedCells, 1u);
    EXPECT_EQ(incrementalStats.ReusedCells, 3u);
    EXPECT_EQ(incrementalStats.SourceHash, fullStats.SourceHash);
    EXPECT_EQ(incremental.Cells[0].SourceHash, initial.Cells[0].SourceHash);
    EXPECT_NE(incremental.Cells[1].SourceHash, initial.Cells[1].SourceHash);

    std::vector<uint8_t> a, b;
    ASSERT_TRUE(incremental.Encode(a));
    ASSERT_TRUE(full.Encode(b));
    ASSERT_EQ(a.size(), b.size());
    EXPECT_EQ(a, b);
}

TEST(Stage12BakingTests, IncrementalBakeUpToDateSkipsRebuild)
{
    const BakeSourceSet sources = MakeSourceSet();
    BakedArtifact initial, second;
    BakeStats initialStats, secondStats;
    std::string error;
    ASSERT_TRUE(WorldBaker::Bake(sources, initial, initialStats, error)) << error;
    const fs::path dir = TestDir("uptodate");
    const fs::path previous = dir / "World.bake";
    ASSERT_TRUE(initial.EncodeToFile(previous));
    const std::vector<uint8_t> before = ReadBytes(previous);

    BakeOptions options;
    options.Incremental = true;
    options.PreviousArtifact = previous;
    ASSERT_TRUE(WorldBaker::Bake(sources, second, secondStats, error, options)) << error;
    EXPECT_TRUE(secondStats.ReusedAll);
    EXPECT_EQ(secondStats.BakedCells, 0u);
    EXPECT_EQ(secondStats.ReusedCells, 4u);
    EXPECT_EQ(second.SourceHash, initialStats.SourceHash);
    std::vector<uint8_t> encoded;
    ASSERT_TRUE(second.Encode(encoded));
    EXPECT_EQ(encoded, before);
}

TEST(Stage12BakingTests, BakedManifestAndPackageManifestVerification)
{
    const fs::path dir = TestDir("manifest");
    const BakeSourceSet sources = MakeSourceSet();
    BakedArtifact artifact;
    BakeStats stats;
    std::string error;
    ASSERT_TRUE(WorldBaker::Bake(sources, artifact, stats, error)) << error;
    const fs::path artifactPath = dir / "World.bake";
    ASSERT_TRUE(artifact.EncodeToFile(artifactPath));

    BakedManifest manifest;
    manifest.Project = "BakingUnitTest";
    manifest.SourceHash = stats.SourceHash;
    manifest.ArtifactPath = "World.bake";
    manifest.Files.push_back(BakedManifest::MakeArtifactEntry(
        dir, artifactPath, artifact.Version, stats.SourceHash));
    ASSERT_TRUE(manifest.SaveToFile(dir / BakedManifest::kFileName, error)) << error;

    BakedManifest loaded;
    ASSERT_TRUE(loaded.LoadFromFile(dir / BakedManifest::kFileName, error)) << error;
    EXPECT_EQ(loaded.SourceHash, stats.SourceHash);
    ASSERT_EQ(loaded.Files.size(), 1u);
    uint64_t bytes = 0u, hash = 0u;
    ASSERT_TRUE(BakedManifest::HashFile(artifactPath, bytes, hash));
    EXPECT_EQ(loaded.Files[0].Hash, hash);
    EXPECT_EQ(loaded.Files[0].Hash,
        Resource::Baking::Fnv1a64(ReadBytes(artifactPath)));
    EXPECT_TRUE(loaded.Verify(dir, error)) << error;

    using Json = Scene::Serialization::JsonValue;
    Json package = Json::Object();
    Json files = Json::Array();
    Json item = Json::Object();
    item["path"] = Json("World.bake");
    item["bytes"] = Json(static_cast<double>(bytes));
    item["hash"] = Json(Resource::Baking::HashToHex(hash));
    files.PushBack(std::move(item));
    package["files"] = std::move(files);
    package["fileCount"] = Json(1.0);
    package["totalBytes"] = Json(static_cast<double>(bytes));
    ASSERT_TRUE(Resource::Baking::MergeBakedIntoPackageManifest(
        package, loaded, dir, error)) << error;
    const Json* bakedNode = package.Find("baked");
    ASSERT_NE(bakedNode, nullptr);
    EXPECT_TRUE(bakedNode->Find("verified")->AsBool());
    EXPECT_TRUE(Resource::Baking::VerifyPackageBakedSection(package, dir, error))
        << error;

    std::vector<uint8_t> tampered = ReadBytes(artifactPath);
    tampered[tampered.size() / 2u] ^= 0x40u;
    {
        std::ofstream out(artifactPath, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(tampered.data()),
            static_cast<std::streamsize>(tampered.size()));
    }
    EXPECT_FALSE(loaded.Verify(dir, error));
    EXPECT_FALSE(Resource::Baking::VerifyPackageBakedSection(package, dir, error));
}

TEST(Stage12BakingTests, BakedWorldLoaderReconstructionMatchesSource)
{
    const BakeSourceSet sources = MakeSourceSet();
    BakedArtifact artifact;
    BakeStats stats;
    std::string error;
    ASSERT_TRUE(WorldBaker::Bake(sources, artifact, stats, error)) << error;

    Resource::Baking::BakedWorldSnapshot snapshot;
    ASSERT_TRUE(BakedWorldLoader::LoadFromArtifact(artifact, snapshot, error)) << error;
    ASSERT_TRUE(snapshot.HasTerrain);
    ASSERT_TRUE(snapshot.HasVegetation);
    EXPECT_EQ(snapshot.NavTiles.size(), 4u);
    EXPECT_TRUE(snapshot.Terrain.IsValid());

    for (float x = 0.0f; x <= 128.0f; x += 16.0f)
    {
        for (float z = 0.0f; z <= 128.0f; z += 16.0f)
        {
            EXPECT_NEAR(snapshot.Terrain.HeightAt(x, z),
                sources.Terrain.HeightAt(x, z), 1e-4f);
            const Math::Vector3 a = snapshot.Terrain.NormalAt(x, z);
            const Math::Vector3 b = sources.Terrain.NormalAt(x, z);
            EXPECT_NEAR(a.X, b.X, 1e-4f);
            EXPECT_NEAR(a.Y, b.Y, 1e-4f);
            EXPECT_NEAR(a.Z, b.Z, 1e-4f);
            float wA[4] = {}, wB[4] = {};
            ASSERT_EQ(snapshot.Terrain.LayerAt(x, z, wA, 4u), 4u);
            ASSERT_EQ(sources.Terrain.LayerAt(x, z, wB, 4u), 4u);
            for (uint32_t l = 0u; l < 4u; ++l) EXPECT_NEAR(wA[l], wB[l], 1e-4f);
        }
    }
    ASSERT_TRUE(snapshot.DensityMap.IsValid());
    for (uint32_t z = 0u; z < 33u; ++z)
    {
        for (uint32_t x = 0u; x < 33u; ++x)
        {
            EXPECT_NEAR(snapshot.DensityMap.At(x, z),
                sources.DensityMap.At(x, z), 1e-6f);
        }
    }

    World::TerrainHeightfield heightfield(snapshot.Terrain);
    World::RoadSystem bakedRoads, sourceRoads;
    ASSERT_TRUE(BakedWorldLoader::HydrateRoads(artifact, bakedRoads, &heightfield, error))
        << error;
    World::TerrainHeightfield sourceHeightfield(sources.Terrain);
    sourceRoads.Initialize(&sourceHeightfield, sources.RoadConfig);
    for (const auto& road : sources.Roads)
    {
        ASSERT_TRUE(sourceRoads.AddRoad(road.RoadId, road.ControlPoints, road.Closed));
    }
    sourceRoads.Update(Math::Vector3::Zero());
    EXPECT_EQ(bakedRoads.GetRoadCount(), sourceRoads.GetRoadCount());
    EXPECT_EQ(bakedRoads.GetMesh().Vertices.size(),
        sourceRoads.GetMesh().Vertices.size());
    EXPECT_EQ(bakedRoads.GetMesh().Indices, sourceRoads.GetMesh().Indices);

    Gameplay::NavigationSystem nav;
    ASSERT_TRUE(nav.Initialize(artifact.NavConfig, &heightfield, &bakedRoads));
    ASSERT_TRUE(BakedWorldLoader::HydrateNavigation(artifact, nav, error)) << error;
    EXPECT_TRUE(nav.IsCellLoaded(Gameplay::NavCellCoord{ 0, 0 }));
    EXPECT_TRUE(nav.IsCellLoaded(Gameplay::NavCellCoord{ 1, 0 }));
    nav.Shutdown();
    bakedRoads.Shutdown();
    sourceRoads.Shutdown();
}

TEST(Stage12BakingTests, AssetCompilerIncrementalAndVerify)
{
    const fs::path dir = TestDir("assetcompiler");
    Editor::EnvironmentEditDocument doc;
    Editor::EnvironmentEditDocument::Settings cfg;
    cfg.TerrainResolution = 33u;
    cfg.TerrainWorldSize = 128.0f;
    cfg.DensityResolution = 33u;
    cfg.DensityWorldSize = 128.0f;
    cfg.CellSize = 64.0f;
    doc.Initialize(cfg);
    const fs::path documentPath = dir / "Environment.json";
    std::string error;
    ASSERT_TRUE(doc.SaveToFile(documentPath, error)) << error;

    Tools::CompileOptions options;
    options.SourcePath = documentPath;
    options.OutputDirectory = dir / "Baked";
    options.Incremental = true;
    Tools::CompileResult result;
    ASSERT_TRUE(Tools::AssetCompiler::Compile(options, result, error)) << error;
    EXPECT_TRUE(result.WroteArtifact);
    EXPECT_TRUE(result.Verified);
    EXPECT_GE(result.TotalCells, 4u);
    const std::vector<uint8_t> firstBytes = ReadBytes(result.ArtifactPath);

    Tools::CompileResult second;
    ASSERT_TRUE(Tools::AssetCompiler::Compile(options, second, error)) << error;
    EXPECT_FALSE(second.WroteArtifact);
    EXPECT_TRUE(second.Verified);
    EXPECT_EQ(second.SourceHash, result.SourceHash);
    EXPECT_EQ(ReadBytes(second.ArtifactPath), firstBytes);
    EXPECT_TRUE(Tools::AssetCompiler::Verify(options.OutputDirectory, error)) << error;

    doc.MarkCellDirty(World::CellCoord{ 0, 0 });
    doc.Terrain.QuantizedHeights[0] =
        static_cast<uint16_t>(doc.Terrain.QuantizedHeights[0] ^ 0x00FFu);
    ASSERT_TRUE(doc.SaveToFile(documentPath, error)) << error;
    Tools::CompileResult third;
    ASSERT_TRUE(Tools::AssetCompiler::Compile(options, third, error)) << error;
    EXPECT_TRUE(third.WroteArtifact);
    EXPECT_TRUE(third.Verified);
    EXPECT_NE(third.SourceHash, result.SourceHash);
    EXPECT_NE(ReadBytes(third.ArtifactPath), firstBytes);
}
