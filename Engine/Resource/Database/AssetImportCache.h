#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>

#include "Resource/Asset/AssetId.h"
#include "Resource/Database/AssetDependencyGraph.h"

namespace Aether::Resource
{

struct AssetImportCacheStats
{
    std::size_t HitCount = 0;
    std::size_t MissCount = 0;
    std::size_t ImportFailureCount = 0;
    std::size_t InvalidationCount = 0;
    std::size_t EntryCount = 0;
};

// Caches imported asset data keyed by (AssetId, source hash, importer version).
// A failed import never overwrites the last good cached value, which mirrors
// ScriptRuntime::ReloadChangedScripts' "keep last good state on failure" rule.
class AssetImportCache
{
public:
    using ImportFunction = std::function<std::shared_ptr<void>(const std::filesystem::path&)>;

    struct Entry
    {
        AssetId Id;
        uint64_t SourceHash = 0;
        int32_t ImporterVersion = 0;
        std::shared_ptr<void> Data;
    };

    std::shared_ptr<void> GetOrImport(AssetId id,
        const std::filesystem::path& sourcePath,
        int32_t importerVersion,
        const ImportFunction& importer);

    bool IsValid(AssetId id, uint64_t sourceHash, int32_t importerVersion) const;
    std::shared_ptr<void> Find(AssetId id) const;

    // Explicitly stores an imported result (used by hot reload).
    void Store(AssetId id, uint64_t sourceHash, int32_t importerVersion,
        std::shared_ptr<void> data);

    bool Invalidate(AssetId id);
    // Invalidates id and every asset in the graph that transitively depends on it.
    std::size_t InvalidateCascade(AssetId id, const AssetDependencyGraph& graph);
    void Clear() noexcept;

    AssetImportCacheStats GetStats() const;

private:
    mutable std::mutex m_mutex;
    std::unordered_map<AssetId, Entry> m_entries;
    AssetImportCacheStats m_stats;
};

} // namespace Aether::Resource
