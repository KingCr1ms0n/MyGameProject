#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>

#include "Core/FileSystem/FileSystem.h"
#include "Resource/Asset/AssetId.h"
#include "Resource/Database/AssetDependencyGraph.h"
#include "Resource/Database/AssetImportCache.h"

namespace Aether::Resource
{

struct AssetReloadResult
{
    std::size_t CheckedCount = 0;
    std::size_t ReloadedCount = 0;
    std::size_t FailedCount = 0;
    std::string LastError;
};

// Watches registered source files and triggers reload when their content hash
// changes. A failed reload keeps the last good hash, cache entry and reload
// count intact (consistent with ScriptRuntime::ReloadChangedScripts); the next
// poll retries until the importer succeeds or the source changes again.
class AssetHotReloader
{
public:
    // Returns the newly imported asset data; nullptr signals a failed reload.
    using ReloadHandler = std::function<std::shared_ptr<void>(AssetId, const std::filesystem::path&)>;

    void Register(AssetId id, const std::filesystem::path& sourcePath,
        int32_t importerVersion = 0);
    bool Unregister(AssetId id);
    void Clear() noexcept;
    std::size_t GetRegisteredCount() const;
    std::size_t GetReloadCount() const noexcept { return m_reloadCount; }
    std::string GetLastError() const;

    void SetReloadHandler(ReloadHandler handler);
    void Bind(AssetImportCache* cache, AssetDependencyGraph* graph) noexcept;

    // Registers a polling directory watcher; any file change triggers Poll().
    Aether::FileSystem::WatchId WatchDirectory(
        const std::filesystem::path& directory, bool recursive = false);
    bool Unwatch(Aether::FileSystem::WatchId id);
    // Polls the watcher and then reloads changed assets. Returns event count.
    std::size_t PollWatches(std::string& error, AssetReloadResult* result = nullptr);

    // Explicitly scans all registered source files. Returns true when no reload failed.
    bool Poll(std::string& error, AssetReloadResult* result = nullptr);

private:
    struct TrackedAsset
    {
        AssetId Id;
        std::filesystem::path SourcePath;
        uint64_t SourceHash = 0;
        int32_t ImporterVersion = 0;
    };

    bool ReloadOne(TrackedAsset& asset, std::string& error);

    mutable std::mutex m_mutex;
    std::unordered_map<AssetId, TrackedAsset> m_assets;
    ReloadHandler m_handler;
    AssetImportCache* m_cache = nullptr;
    AssetDependencyGraph* m_graph = nullptr;
    Aether::FileSystem::FileSystem m_fileSystem;
    std::size_t m_reloadCount = 0;
    std::string m_lastError;
};

} // namespace Aether::Resource
