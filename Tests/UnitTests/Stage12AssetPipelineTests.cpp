#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "Core/FileSystem/FileSystem.h"
#include "Resource/Database/AssetDependencyGraph.h"
#include "Resource/Database/AssetHotReloader.h"
#include "Resource/Database/AssetImportCache.h"
#include "Resource/Database/AssetMetadata.h"

namespace
{

using namespace Aether::Resource;
namespace FS = Aether::FileSystem;

std::filesystem::path TempAssetDir(const char* name)
{
    const std::filesystem::path dir =
        std::filesystem::path(AETHER_TEST_TEMP_DIR) / "Stage12AssetPipeline" / name;
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    FS::EnsureDirectory(dir);
    return dir;
}

uint64_t HashOf(const std::string& text)
{
    return AssetMetadataStore::ComputeHash(text.data(), text.size());
}

std::shared_ptr<void> MakeStringAsset(const std::string& text)
{
    return std::make_shared<std::string>(text);
}

std::vector<AssetId> Sorted(std::vector<AssetId> ids)
{
    std::sort(ids.begin(), ids.end());
    return ids;
}

} // namespace

TEST(Stage12AssetPipelineTests, DependencyGraphDetectsCyclesAndSupportsRemoval)
{
    AssetDependencyGraph graph;
    const AssetId a = AssetId::FromPath(AssetType::Texture, "a.dds");
    const AssetId b = AssetId::FromPath(AssetType::Material, "b.mat");
    const AssetId c = AssetId::FromPath(AssetType::Scene, "c.scene");

    EXPECT_TRUE(graph.AddEdge(b, a));
    EXPECT_TRUE(graph.AddEdge(c, b));
    EXPECT_FALSE(graph.AddEdge(a, a));          // self-loop rejected
    EXPECT_FALSE(graph.AddEdge(a, c));          // b->a plus c->b means a->c closes a cycle
    EXPECT_FALSE(graph.HasCycle());
    EXPECT_TRUE(graph.HasEdge(c, b));
    EXPECT_EQ(graph.GetEdgeCount(), 2u);
    EXPECT_EQ(graph.GetTransitiveDependencies(c),
        Sorted({a, b}));

    EXPECT_TRUE(graph.RemoveEdge(c, b));
    EXPECT_EQ(graph.GetTransitiveDependencies(c).size(), 0u);
    EXPECT_FALSE(graph.HasEdge(c, b));
    EXPECT_TRUE(graph.RemoveNode(b));
    EXPECT_EQ(graph.GetNodeCount(), 2u);
    EXPECT_EQ(graph.GetEdgeCount(), 0u);
    EXPECT_EQ(graph.GetDependents(a).size(), 0u);
}

TEST(Stage12AssetPipelineTests, DependencyGraphCascadingInvalidation)
{
    AssetDependencyGraph graph;
    const AssetId texture = AssetId::FromPath(AssetType::Texture, "grass.albedo");
    const AssetId material = AssetId::FromPath(AssetType::Material, "grass.mat");
    const AssetId scene = AssetId::FromPath(AssetType::Scene, "world.scene");
    const AssetId unrelated = AssetId::FromPath(AssetType::Audio, "ambient.wav");
    const AssetId other = AssetId::FromPath(AssetType::Audio, "other.wav");

    ASSERT_TRUE(graph.AddEdge(material, texture));
    ASSERT_TRUE(graph.AddEdge(scene, material));
    ASSERT_TRUE(graph.AddEdge(unrelated, other));

    EXPECT_EQ(graph.GetDependencies(material), Sorted({texture}));
    EXPECT_EQ(graph.GetDependents(texture), Sorted({material}));
    EXPECT_EQ(graph.GetInvalidatedBy(texture),
        Sorted({texture, material, scene}));
    EXPECT_EQ(graph.GetInvalidatedBy(material),
        Sorted({material, scene}));
    EXPECT_EQ(graph.GetInvalidatedBy(scene), Sorted({scene}));
    EXPECT_EQ(graph.GetInvalidatedBy(unrelated), Sorted({unrelated}));
    EXPECT_EQ(graph.GetTransitiveDependencies(scene).size(), 2u);
}

TEST(Stage12AssetPipelineTests, MetadataRoundTripAndHashing)
{
    const auto dir = TempAssetDir("Metadata");
    const auto source = dir / "source.bin";
    ASSERT_TRUE(FS::WriteAllBytes(source, {1, 2, 3, 4}));

    const uint64_t hash1 = AssetMetadataStore::ComputeHash(source);
    EXPECT_EQ(hash1, AssetMetadataStore::ComputeHash(source));
    EXPECT_NE(hash1, HashOf("different"));
    EXPECT_EQ(AssetMetadataStore::GetMetadataPath(source).extension().string(), ".meta");

    AssetMetadata metadata;
    metadata.Id = AssetId::FromPath(AssetType::Mesh, "source.bin");
    metadata.Type = AssetType::Mesh;
    metadata.SourcePath = "source.bin";
    metadata.ImportedPath = "cache/source.mesh";
    metadata.SourceHash = hash1;
    metadata.ImportedHash = HashOf("imported");
    metadata.ImporterVersion = 7;
    metadata.LastImportTimestamp = 123456789ULL;
    metadata.Dependencies = {
        AssetId::FromPath(AssetType::Texture, "albedo.dds"),
        AssetId::FromPath(AssetType::Material, "pbr.mat")
    };
    metadata.Custom["compression"] = "lz4";
    metadata.Custom["author"] = "aether";

    AssetMetadataStore store;
    ASSERT_TRUE(store.SaveForSource(source, metadata));
    EXPECT_TRUE(FS::Exists(AssetMetadataStore::GetMetadataPath(source)));

    AssetMetadata loaded;
    ASSERT_TRUE(store.LoadForSource(source, loaded));
    EXPECT_EQ(loaded.Id, metadata.Id);
    EXPECT_EQ(loaded.Type, metadata.Type);
    EXPECT_EQ(loaded.SourcePath, metadata.SourcePath);
    EXPECT_EQ(loaded.ImportedPath, metadata.ImportedPath);
    EXPECT_EQ(loaded.SourceHash, metadata.SourceHash);
    EXPECT_EQ(loaded.ImportedHash, metadata.ImportedHash);
    EXPECT_EQ(loaded.ImporterVersion, metadata.ImporterVersion);
    EXPECT_EQ(loaded.LastImportTimestamp, metadata.LastImportTimestamp);
    EXPECT_EQ(loaded.Dependencies, metadata.Dependencies);
    EXPECT_EQ(loaded.Custom, metadata.Custom);

    AssetMetadata invalid;
    EXPECT_FALSE(store.FromText("[Asset]\ntype=2\n", invalid));
    EXPECT_FALSE(store.Save(AssetMetadataStore::GetMetadataPath(dir / "missing.bin"), invalid));

    ASSERT_TRUE(FS::WriteAllBytes(source, {1, 2, 3, 5}));
    EXPECT_NE(AssetMetadataStore::ComputeHash(source), hash1);
}

TEST(Stage12AssetPipelineTests, ImportCacheHitMissVersionAndFailurePreservation)
{
    const auto dir = TempAssetDir("ImportCache");
    const auto source = dir / "asset.dat";
    ASSERT_TRUE(FS::WriteAllBytes(source, {10, 20, 30}));

    const AssetId id = AssetId::FromPath(AssetType::Mesh, "asset.dat");
    AssetImportCache cache;
    int importCalls = 0;
    const auto importer = [&](const std::filesystem::path& path)
    {
        ++importCalls;
        return MakeStringAsset(FS::ReadAllBytes(path).size() == 3 ? "v1" : "v2");
    };

    auto first = cache.GetOrImport(id, source, 1, importer);
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(importCalls, 1);
    EXPECT_EQ(cache.GetStats().HitCount, 0u);
    EXPECT_EQ(cache.GetStats().MissCount, 1u);

    EXPECT_EQ(cache.GetOrImport(id, source, 1, importer), first);
    EXPECT_EQ(importCalls, 1);
    EXPECT_EQ(cache.GetStats().HitCount, 1u);
    EXPECT_TRUE(cache.IsValid(id, AssetMetadataStore::ComputeHash(source), 1));

    // Importer version bump invalidates the cache even when source bytes are unchanged.
    auto versioned = cache.GetOrImport(id, source, 2, importer);
    EXPECT_EQ(importCalls, 2);
    EXPECT_NE(versioned, nullptr);
    EXPECT_EQ(*std::static_pointer_cast<std::string>(versioned), "v1");
    EXPECT_EQ(cache.GetStats().MissCount, 2u);

    // Source content change invalidates the cache.
    ASSERT_TRUE(FS::WriteAllBytes(source, {10, 20, 30, 40}));
    auto updated = cache.GetOrImport(id, source, 2, importer);
    EXPECT_EQ(importCalls, 3);
    EXPECT_EQ(*std::static_pointer_cast<std::string>(updated), "v2");

    // A failed import must not overwrite the last good cached value.
    const auto failing = [](const std::filesystem::path&) -> std::shared_ptr<void>
    {
        return nullptr;
    };
    ASSERT_TRUE(FS::WriteAllBytes(source, {10, 20, 30, 40, 50}));
    EXPECT_EQ(cache.GetOrImport(id, source, 2, failing), nullptr);
    EXPECT_EQ(cache.Find(id), updated);
    EXPECT_EQ(cache.GetStats().ImportFailureCount, 1u);

    const auto throwing = [](const std::filesystem::path&) -> std::shared_ptr<void>
    {
        throw std::runtime_error("import error");
    };
    ASSERT_TRUE(FS::WriteAllBytes(source, {10, 20, 30, 40, 50, 60}));
    EXPECT_EQ(cache.GetOrImport(id, source, 2, throwing), nullptr);
    EXPECT_EQ(cache.Find(id), updated);
    EXPECT_EQ(cache.GetStats().ImportFailureCount, 2u);

    EXPECT_TRUE(cache.Invalidate(id));
    EXPECT_FALSE(cache.Invalidate(id));
    EXPECT_EQ(cache.Find(id), nullptr);
    EXPECT_EQ(cache.GetStats().InvalidationCount, 1u);
}

TEST(Stage12AssetPipelineTests, ImportCacheCascadeInvalidation)
{
    AssetDependencyGraph graph;
    const AssetId texture = AssetId::FromPath(AssetType::Texture, "t.dds");
    const AssetId material = AssetId::FromPath(AssetType::Material, "m.mat");
    const AssetId scene = AssetId::FromPath(AssetType::Scene, "s.scene");
    ASSERT_TRUE(graph.AddEdge(material, texture));
    ASSERT_TRUE(graph.AddEdge(scene, material));

    AssetImportCache cache;
    cache.Store(texture, 1, 1, MakeStringAsset("t"));
    cache.Store(material, 2, 1, MakeStringAsset("m"));
    cache.Store(scene, 3, 1, MakeStringAsset("s"));
    EXPECT_EQ(cache.GetStats().EntryCount, 3u);

    EXPECT_EQ(cache.InvalidateCascade(texture, graph), 3u);
    EXPECT_EQ(cache.Find(texture), nullptr);
    EXPECT_EQ(cache.Find(material), nullptr);
    EXPECT_EQ(cache.Find(scene), nullptr);
    EXPECT_EQ(cache.GetStats().EntryCount, 0u);
}

TEST(Stage12AssetPipelineTests, HotReloadDetectsChangeAndInvalidatesDependents)
{
    const auto dir = TempAssetDir("HotReload");
    const auto source = dir / "base.txt";
    ASSERT_TRUE(FS::WriteAllBytes(source, {1, 2, 3}));

    const AssetId texture = AssetId::FromPath(AssetType::Texture, "base.txt");
    const AssetId material = AssetId::FromPath(AssetType::Material, "derived.mat");
    const AssetId scene = AssetId::FromPath(AssetType::Scene, "derived.scene");

    AssetDependencyGraph graph;
    ASSERT_TRUE(graph.AddEdge(material, texture));
    ASSERT_TRUE(graph.AddEdge(scene, material));

    AssetImportCache cache;
    const auto importer = [](const std::filesystem::path& path)
    {
        return MakeStringAsset(std::to_string(FS::ReadAllBytes(path).size()));
    };
    const auto initial = cache.GetOrImport(texture, source, 1, importer);
    cache.Store(material, 10, 1, MakeStringAsset("material"));
    cache.Store(scene, 11, 1, MakeStringAsset("scene"));

    AssetHotReloader reloader;
    reloader.Bind(&cache, &graph);
    reloader.Register(texture, source, 1);
    reloader.SetReloadHandler([&](AssetId, const std::filesystem::path& path)
    {
        return importer(path);
    });

    const auto watch = reloader.WatchDirectory(dir);
    ASSERT_NE(watch, FS::kInvalidWatch);

    std::string error;
    AssetReloadResult firstPoll;
    EXPECT_EQ(reloader.PollWatches(error, &firstPoll), 0u);
    EXPECT_EQ(firstPoll.ReloadedCount, 0u);
    EXPECT_EQ(reloader.GetReloadCount(), 0u);

    ASSERT_TRUE(FS::WriteAllBytes(source, {1, 2, 3, 4}));
    AssetReloadResult secondPoll;
    EXPECT_GE(reloader.PollWatches(error, &secondPoll), 1u);
    EXPECT_TRUE(error.empty());
    EXPECT_EQ(secondPoll.ReloadedCount, 1u);
    EXPECT_EQ(secondPoll.FailedCount, 0u);
    EXPECT_EQ(reloader.GetReloadCount(), 1u);

    const auto reloaded = cache.Find(texture);
    ASSERT_NE(reloaded, nullptr);
    EXPECT_NE(reloaded, initial);
    EXPECT_EQ(*std::static_pointer_cast<std::string>(reloaded), "4");
    EXPECT_EQ(cache.Find(material), nullptr);
    EXPECT_EQ(cache.Find(scene), nullptr);

    EXPECT_TRUE(reloader.Unwatch(watch));
    EXPECT_TRUE(reloader.Unregister(texture));
    EXPECT_EQ(reloader.GetRegisteredCount(), 0u);
}

TEST(Stage12AssetPipelineTests, HotReloadFailureDoesNotOverwriteLastGoodState)
{
    const auto dir = TempAssetDir("HotReloadFailure");
    const auto source = dir / "data.txt";
    ASSERT_TRUE(FS::WriteAllBytes(source, {1}));

    const AssetId id = AssetId::FromPath(AssetType::Shader, "data.txt");
    AssetImportCache cache;
    const auto good = MakeStringAsset("good");
    cache.Store(id, AssetMetadataStore::ComputeHash(source), 1, good);

    bool allowImport = true;
    AssetHotReloader reloader;
    reloader.Bind(&cache, nullptr);
    reloader.Register(id, source, 1);
    reloader.SetReloadHandler([&](AssetId, const std::filesystem::path&)
    {
        return allowImport ? MakeStringAsset("reloaded") : nullptr;
    });

    ASSERT_TRUE(FS::WriteAllBytes(source, {2}));
    allowImport = false;
    std::string error;
    AssetReloadResult failed;
    EXPECT_FALSE(reloader.Poll(error, &failed));
    EXPECT_FALSE(error.empty());
    EXPECT_EQ(failed.FailedCount, 1u);
    EXPECT_EQ(failed.ReloadedCount, 0u);
    EXPECT_EQ(reloader.GetReloadCount(), 0u);
    EXPECT_EQ(reloader.GetLastError(), error);
    EXPECT_EQ(cache.Find(id), good); // last good state preserved

    // Failure does not advance the recorded hash, so the next poll retries.
    allowImport = true;
    AssetReloadResult recovered;
    EXPECT_TRUE(reloader.Poll(error, &recovered));
    EXPECT_EQ(recovered.ReloadedCount, 1u);
    EXPECT_EQ(reloader.GetReloadCount(), 1u);
    EXPECT_EQ(*std::static_pointer_cast<std::string>(cache.Find(id)), "reloaded");
}

TEST(Stage12AssetPipelineTests, ConcurrentPipelineAccessIsSafe)
{
    const auto dir = TempAssetDir("Concurrent");
    AssetDependencyGraph graph;
    AssetImportCache cache;
    AssetMetadataStore metadataStore;

    constexpr int kThreadCount = 8;
    std::vector<std::thread> threads;
    threads.reserve(kThreadCount);
    for (int t = 0; t < kThreadCount; ++t)
    {
        threads.emplace_back([&, t]()
        {
            const AssetId id = AssetId::FromPath(
                AssetType::Mesh, "mesh_" + std::to_string(t) + ".obj");
            const AssetId child = AssetId::FromPath(
                AssetType::Material, "mat_" + std::to_string(t) + ".mat");
            const auto file = dir / ("mesh_" + std::to_string(t) + ".bin");
            const std::string payload = "payload_" + std::to_string(t);
            FS::WriteAllBytes(file,
                std::vector<uint8_t>(payload.begin(), payload.end()));

            graph.AddEdge(child, id);
            cache.GetOrImport(id, file, 1,
                [&](const std::filesystem::path&) { return MakeStringAsset(payload); });
            cache.InvalidateCascade(id, graph);

            AssetMetadata metadata;
            metadata.Id = id;
            metadata.Type = AssetType::Mesh;
            metadata.SourcePath = file.filename().string();
            metadata.SourceHash = AssetMetadataStore::ComputeHash(file);
            metadataStore.SaveForSource(file, metadata);
            AssetMetadata loaded;
            metadataStore.LoadForSource(file, loaded);
            EXPECT_EQ(loaded.Id, id);
        });
    }
    for (auto& thread : threads)
    {
        thread.join();
    }

    EXPECT_FALSE(graph.HasCycle());
    EXPECT_EQ(graph.GetNodeCount(), 16u);
    EXPECT_EQ(graph.GetEdgeCount(), 8u);
    EXPECT_EQ(cache.GetStats().EntryCount, 0u);
    EXPECT_EQ(cache.GetStats().MissCount, 8u);
}
