#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <typeindex>
#include <unordered_map>
#include <vector>

#include "Core/Threading/TaskGraph.h"
#include "Resource/Asset/AssetId.h"
#include "Resource/Asset/AssetTypes.h"

namespace Aether::Resource
{

struct AssetRecord
{
    AssetId Id;
    AssetType Type = AssetType::Unknown;
    AssetOrigin Origin = AssetOrigin::Source;
    std::string SourcePath;   // canonical relative path (stable identity)
    std::string ImportedPath; // optional derived/cache path
    uint32_t RefCount = 0;
    std::type_index DataType = std::type_index(typeid(void));
    std::shared_ptr<void> Data;
};

// Registry, cache, reference counting and import dispatch for engine assets.
// Asset identity is (AssetType, canonical relative path) hashed into AssetId;
// no absolute path is stored as identity. LoadAsync offloads CPU import while
// GPU resource creation remains the caller's (render-thread) responsibility.
class AssetManager
{
public:
    using ImportFunction = std::function<std::shared_ptr<void>(const std::string& sourcePath)>;

    void SetRootDirectory(std::filesystem::path root);
    const std::filesystem::path& GetRootDirectory() const noexcept { return m_root; }
    std::filesystem::path ResolveFilePath(std::string_view relativePath) const;

    void RegisterImporter(AssetType type, ImportFunction importer);
    bool HasImporter(AssetType type) const;

    // Register or replace a cached CPU/runtime asset.
    bool Register(AssetId id, std::string sourcePath, AssetOrigin origin,
        std::shared_ptr<void> data, std::type_index dataType);

    template <typename T>
    bool Register(AssetType type, std::string_view sourcePath, AssetOrigin origin,
        std::shared_ptr<T> data)
    {
        return Register(AssetId::FromPath(type, sourcePath), std::string(sourcePath),
            origin, std::static_pointer_cast<void>(data), std::type_index(typeid(T)));
    }

    // Register a source-only record (no imported CPU data yet).
    bool RegisterSource(AssetType type, std::string_view relativePath)
    {
        const std::string canonical = CanonicalizeAssetPath(relativePath);
        return Register(AssetId::FromPath(type, canonical), canonical,
            AssetOrigin::Source, nullptr, std::type_index(typeid(void)));
    }

    const AssetRecord* Find(AssetId id) const;
    const AssetRecord* FindByPath(AssetType type, std::string_view relativePath) const;
    std::vector<AssetRecord> GetRecords() const;
    std::size_t GetRecordCount() const;
    std::size_t GetLoadedCount() const;

    // Returns nullptr when the asset is missing, an importer is unavailable or
    // the cached object's type does not match T.
    template <typename T>
    std::shared_ptr<T> Load(AssetType type, std::string_view relativePath)
    {
        const std::string canonical = CanonicalizeAssetPath(relativePath);
        const AssetId id = AssetId::FromPath(type, canonical);
        if (!id.IsValid()) return nullptr;
        // Do not overwrite an already-imported cache entry when loading by path.
        if (const AssetRecord* existing = Find(id))
        {
            if (existing->Data)
            {
                return existing->DataType == std::type_index(typeid(T))
                    ? std::static_pointer_cast<T>(existing->Data) : nullptr;
            }
        }
        Register(id, canonical, AssetOrigin::Source, nullptr, std::type_index(typeid(T)));
        return Load<T>(id);
    }

    template <typename T>
    std::shared_ptr<T> Load(AssetId id)
    {
        return std::static_pointer_cast<T>(LoadUntyped(id, std::type_index(typeid(T))));
    }

    // CPU-side import runs on the shared TaskGraph pool; GPU resource
    // creation remains the caller's (render-thread) responsibility.
    template <typename T>
    std::future<std::shared_ptr<T>> LoadAsync(AssetType type, std::string_view relativePath)
    {
        const std::string path(relativePath);
        auto promise = std::make_shared<std::promise<std::shared_ptr<T>>>();
        std::future<std::shared_ptr<T>> future = promise->get_future();
        Threading::GlobalTaskGraph().Submit([this, type, path, promise]()
        {
            promise->set_value(Load<T>(type, path));
        });
        return future;
    }

    bool AddRef(AssetId id);
    bool Release(AssetId id);
    std::size_t UnloadUnused();
    void Clear() noexcept;

private:
    std::shared_ptr<void> LoadUntyped(AssetId id, std::type_index requestedType);

    std::filesystem::path m_root;
    std::unordered_map<AssetType, ImportFunction> m_importers;
    mutable std::mutex m_mutex;
    std::unordered_map<AssetId, AssetRecord> m_records;
};

} // namespace Aether::Resource
