#include "Resource/Database/AssetHotReloader.h"

#include "Resource/Database/AssetMetadata.h"

namespace Aether::Resource
{

void AssetHotReloader::Register(AssetId id, const std::filesystem::path& sourcePath,
    int32_t importerVersion)
{
    if (!id.IsValid())
    {
        return;
    }
    TrackedAsset asset;
    asset.Id = id;
    asset.SourcePath = sourcePath;
    asset.ImporterVersion = importerVersion;
    asset.SourceHash = AssetMetadataStore::ComputeHash(sourcePath);

    std::lock_guard<std::mutex> lock(m_mutex);
    m_assets[id] = std::move(asset);
}

bool AssetHotReloader::Unregister(AssetId id)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_assets.erase(id) > 0;
}

void AssetHotReloader::Clear() noexcept
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_assets.clear();
    m_fileSystem.ClearWatches();
    m_lastError.clear();
}

std::size_t AssetHotReloader::GetRegisteredCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_assets.size();
}

std::string AssetHotReloader::GetLastError() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_lastError;
}

void AssetHotReloader::SetReloadHandler(ReloadHandler handler)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_handler = std::move(handler);
}

void AssetHotReloader::Bind(AssetImportCache* cache,
    AssetDependencyGraph* graph) noexcept
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_cache = cache;
    m_graph = graph;
}

Aether::FileSystem::WatchId AssetHotReloader::WatchDirectory(
    const std::filesystem::path& directory, bool recursive)
{
    return m_fileSystem.WatchDirectory(directory,
        [](const Aether::FileSystem::FileChangeEvent&) {}, recursive);
}

bool AssetHotReloader::Unwatch(Aether::FileSystem::WatchId id)
{
    return m_fileSystem.Unwatch(id);
}

std::size_t AssetHotReloader::PollWatches(std::string& error,
    AssetReloadResult* result)
{
    const std::size_t events = m_fileSystem.PollWatches();
    Poll(error, result);
    return events;
}

bool AssetHotReloader::Poll(std::string& error, AssetReloadResult* result)
{
    AssetReloadResult local;
    std::string firstError;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (auto& [id, asset] : m_assets)
        {
            (void)id;
            ++local.CheckedCount;
            const uint64_t currentHash = AssetMetadataStore::ComputeHash(asset.SourcePath);
            if (currentHash == asset.SourceHash)
            {
                continue;
            }
            std::string reloadError;
            if (ReloadOne(asset, reloadError))
            {
                ++local.ReloadedCount;
            }
            else
            {
                ++local.FailedCount;
                if (firstError.empty())
                {
                    firstError = reloadError;
                }
            }
        }
        m_lastError = firstError;
    }
    error = firstError;
    if (result)
    {
        *result = local;
        result->LastError = firstError;
    }
    return local.FailedCount == 0;
}

bool AssetHotReloader::ReloadOne(TrackedAsset& asset, std::string& error)
{
    error.clear();
    const uint64_t currentHash = AssetMetadataStore::ComputeHash(asset.SourcePath);
    if (!Aether::FileSystem::IsRegularFile(asset.SourcePath))
    {
        error = "Source file disappeared: " + asset.SourcePath.generic_string();
        return false;
    }
    if (!m_handler)
    {
        error = "No reload handler registered for: " + asset.SourcePath.generic_string();
        return false;
    }

    // Invoke the importer first; only after it succeeds do we advance the
    // recorded hash and invalidate derived cache entries. A failed reload
    // therefore never destroys the last known good data.
    std::shared_ptr<void> imported;
    try
    {
        imported = m_handler(asset.Id, asset.SourcePath);
    }
    catch (const std::exception& ex)
    {
        error = asset.SourcePath.generic_string() + ": " + ex.what();
        return false;
    }
    catch (...)
    {
        error = asset.SourcePath.generic_string() + ": unknown import failure";
        return false;
    }
    if (!imported)
    {
        error = "Reload failed: " + asset.SourcePath.generic_string();
        return false;
    }

    asset.SourceHash = currentHash;
    ++m_reloadCount;
    if (m_cache)
    {
        if (m_graph)
        {
            m_cache->InvalidateCascade(asset.Id, *m_graph);
        }
        else
        {
            m_cache->Invalidate(asset.Id);
        }
        m_cache->Store(asset.Id, currentHash, asset.ImporterVersion, imported);
    }
    return true;
}

} // namespace Aether::Resource
