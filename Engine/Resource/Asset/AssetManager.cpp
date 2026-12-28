#include "Resource/Asset/AssetManager.h"

#include <algorithm>
#include <chrono>
#include <utility>

#include "Core/Profiling/PerformanceStats.h"

namespace Aether::Resource
{

void AssetManager::SetRootDirectory(std::filesystem::path root)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_root = std::move(root);
}

std::filesystem::path AssetManager::ResolveFilePath(std::string_view relativePath) const
{
    const std::string canonical = CanonicalizeAssetPath(relativePath);
    std::filesystem::path path(canonical);
    if (path.is_absolute())
    {
        return path;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_root.empty() ? path : (m_root / path);
}

void AssetManager::RegisterImporter(AssetType type, ImportFunction importer)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_importers[type] = std::move(importer);
}

bool AssetManager::HasImporter(AssetType type) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_importers.find(type) != m_importers.end();
}

bool AssetManager::Register(AssetId id, std::string sourcePath, AssetOrigin origin,
    std::shared_ptr<void> data, std::type_index dataType)
{
    if (!id.IsValid())
    {
        return false;
    }
    const std::string canonical = CanonicalizeAssetPath(sourcePath);
    if (id != AssetId::FromPath(id.GetType(), canonical))
    {
        return false; // reject inconsistent identity
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_records.find(id);
    if (it != m_records.end())
    {
        if (it->second.SourcePath != canonical)
        {
            return false; // hash collision between different paths
        }
        it->second.Origin = origin;
        it->second.DataType = dataType;
        it->second.Data = std::move(data);
        return true;
    }

    AssetRecord record;
    record.Id = id;
    record.Type = id.GetType();
    record.Origin = origin;
    record.SourcePath = canonical;
    record.DataType = dataType;
    record.Data = std::move(data);
    m_records.emplace(id, std::move(record));
    return true;
}

const AssetRecord* AssetManager::Find(AssetId id) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_records.find(id);
    return it == m_records.end() ? nullptr : &it->second;
}

const AssetRecord* AssetManager::FindByPath(AssetType type, std::string_view relativePath) const
{
    return Find(AssetId::FromPath(type, relativePath));
}

std::vector<AssetRecord> AssetManager::GetRecords() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<AssetRecord> result;
    result.reserve(m_records.size());
    for (const auto& pair : m_records)
    {
        result.push_back(pair.second);
    }
    std::sort(result.begin(), result.end(),
        [](const AssetRecord& a, const AssetRecord& b) { return a.Id.GetHash() < b.Id.GetHash(); });
    return result;
}

std::size_t AssetManager::GetRecordCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_records.size();
}

std::size_t AssetManager::GetLoadedCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::size_t count = 0;
    for (const auto& pair : m_records)
    {
        if (pair.second.Data) ++count;
    }
    return count;
}

std::shared_ptr<void> AssetManager::LoadUntyped(AssetId id, std::type_index requestedType)
{
    if (!id.IsValid())
    {
        return nullptr;
    }

    ImportFunction importer;
    std::string sourcePath;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_records.find(id);
        if (it == m_records.end())
        {
            return nullptr; // path unknown; load by (type, path) first
        }
        if (it->second.Data)
        {
            return it->second.DataType == requestedType ? it->second.Data : nullptr;
        }
        const auto importerIt = m_importers.find(id.GetType());
        if (importerIt == m_importers.end())
        {
            return nullptr;
        }
        importer = importerIt->second;
        sourcePath = it->second.SourcePath;
    }

    std::shared_ptr<void> imported;
    const auto loadStart = std::chrono::steady_clock::now();
    try
    {
        imported = importer(sourcePath);
    }
    catch (...)
    {
        Profiling::GlobalPerformanceStats().RecordResourceLoad(
            std::chrono::duration<float, std::milli>(
                std::chrono::steady_clock::now() - loadStart).count());
        return nullptr;
    }
    const float loadMs = std::chrono::duration<float, std::milli>(
        std::chrono::steady_clock::now() - loadStart).count();
    Profiling::GlobalPerformanceStats().RecordResourceLoad(loadMs);
    if (!imported)
    {
        return nullptr;
    }
    Register(id, sourcePath, AssetOrigin::Imported, imported, requestedType);
    return imported;
}

bool AssetManager::AddRef(AssetId id)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_records.find(id);
    if (it == m_records.end()) return false;
    ++it->second.RefCount;
    return true;
}

bool AssetManager::Release(AssetId id)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_records.find(id);
    if (it == m_records.end() || it->second.RefCount == 0) return false;
    --it->second.RefCount;
    return true;
}

std::size_t AssetManager::UnloadUnused()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::size_t unloaded = 0;
    for (auto& pair : m_records)
    {
        AssetRecord& record = pair.second;
        if (record.RefCount == 0 && record.Data)
        {
            record.Data.reset();
            record.Origin = AssetOrigin::Source;
            ++unloaded;
        }
    }
    return unloaded;
}

void AssetManager::Clear() noexcept
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_records.clear();
}

} // namespace Aether::Resource
