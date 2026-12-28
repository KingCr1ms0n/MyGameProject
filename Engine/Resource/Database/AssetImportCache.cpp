#include "Resource/Database/AssetImportCache.h"

#include "Core/FileSystem/FileSystem.h"
#include "Resource/Database/AssetMetadata.h"

namespace Aether::Resource
{

std::shared_ptr<void> AssetImportCache::GetOrImport(AssetId id,
    const std::filesystem::path& sourcePath,
    int32_t importerVersion,
    const ImportFunction& importer)
{
    if (!id.IsValid() || !importer)
    {
        return nullptr;
    }

    const uint64_t sourceHash = AssetMetadataStore::ComputeHash(sourcePath);
    if (sourceHash == 0 && !Aether::FileSystem::IsRegularFile(sourcePath))
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        ++m_stats.MissCount;
        ++m_stats.ImportFailureCount;
        return nullptr;
    }

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_entries.find(id);
        if (it != m_entries.end() && it->second.Data &&
            it->second.SourceHash == sourceHash &&
            it->second.ImporterVersion == importerVersion)
        {
            ++m_stats.HitCount;
            return it->second.Data;
        }
    }

    std::shared_ptr<void> imported;
    try
    {
        imported = importer(sourcePath);
    }
    catch (...)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        ++m_stats.MissCount;
        ++m_stats.ImportFailureCount;
        return nullptr;
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    if (!imported)
    {
        ++m_stats.MissCount;
        ++m_stats.ImportFailureCount;
        return nullptr;
    }

    ++m_stats.MissCount;
    Entry& entry = m_entries[id];
    entry.Id = id;
    entry.SourceHash = sourceHash;
    entry.ImporterVersion = importerVersion;
    entry.Data = imported;
    return imported;
}

bool AssetImportCache::IsValid(AssetId id, uint64_t sourceHash,
    int32_t importerVersion) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_entries.find(id);
    return it != m_entries.end() && it->second.Data &&
        it->second.SourceHash == sourceHash &&
        it->second.ImporterVersion == importerVersion;
}

std::shared_ptr<void> AssetImportCache::Find(AssetId id) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_entries.find(id);
    return it == m_entries.end() ? nullptr : it->second.Data;
}

void AssetImportCache::Store(AssetId id, uint64_t sourceHash,
    int32_t importerVersion, std::shared_ptr<void> data)
{
    if (!id.IsValid() || !data)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    Entry& entry = m_entries[id];
    entry.Id = id;
    entry.SourceHash = sourceHash;
    entry.ImporterVersion = importerVersion;
    entry.Data = std::move(data);
}

bool AssetImportCache::Invalidate(AssetId id)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_entries.erase(id) == 0)
    {
        return false;
    }
    ++m_stats.InvalidationCount;
    return true;
}

std::size_t AssetImportCache::InvalidateCascade(AssetId id,
    const AssetDependencyGraph& graph)
{
    std::size_t removed = 0;
    for (AssetId affected : graph.GetInvalidatedBy(id))
    {
        if (Invalidate(affected))
        {
            ++removed;
        }
    }
    return removed;
}

void AssetImportCache::Clear() noexcept
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_entries.clear();
}

AssetImportCacheStats AssetImportCache::GetStats() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    AssetImportCacheStats stats = m_stats;
    stats.EntryCount = m_entries.size();
    return stats;
}

} // namespace Aether::Resource
