#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "Resource/Asset/AssetId.h"
#include "Resource/Asset/AssetTypes.h"

namespace Aether::Resource
{

struct AssetMetadata
{
    AssetId Id;
    AssetType Type = AssetType::Unknown;
    std::string SourcePath;
    std::string ImportedPath;
    uint64_t SourceHash = 0;
    uint64_t ImportedHash = 0;
    int32_t ImporterVersion = 0;
    uint64_t LastImportTimestamp = 0;
    std::vector<AssetId> Dependencies;
    std::map<std::string, std::string> Custom;

    bool IsValid() const noexcept { return Id.IsValid(); }
};

// .meta sidecar serialization using the Core sectioned key=value format.
// Stores source/importer hashes, version and dependency IDs so import caches
// can be validated incrementally.
class AssetMetadataStore
{
public:
    static std::filesystem::path GetMetadataPath(const std::filesystem::path& sourcePath);
    static uint64_t ComputeHash(const std::filesystem::path& filePath);
    static uint64_t ComputeHash(const void* data, std::size_t size);

    bool Save(const std::filesystem::path& metaPath, const AssetMetadata& metadata) const;
    bool Load(const std::filesystem::path& metaPath, AssetMetadata& outMetadata) const;
    bool LoadForSource(const std::filesystem::path& sourcePath, AssetMetadata& outMetadata) const;
    bool SaveForSource(const std::filesystem::path& sourcePath, const AssetMetadata& metadata) const;

    std::string ToText(const AssetMetadata& metadata) const;
    bool FromText(std::string_view text, AssetMetadata& outMetadata) const;
};

} // namespace Aether::Resource
