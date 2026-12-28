#include "Resource/Database/AssetMetadata.h"

#include "Core/Config/Config.h"
#include "Core/FileSystem/FileSystem.h"

#include <charconv>
#include <fstream>
#include <sstream>

namespace Aether::Resource
{

namespace
{

uint64_t ParseUint64(std::string_view text, uint64_t fallback = 0)
{
    uint64_t value = 0;
    const auto [ptr, ec] = std::from_chars(
        text.data(), text.data() + text.size(), value);
    return ec == std::errc{} && ptr == text.data() + text.size() ? value : fallback;
}

int32_t ParseInt32(std::string_view text, int32_t fallback = 0)
{
    int32_t value = 0;
    const auto [ptr, ec] = std::from_chars(
        text.data(), text.data() + text.size(), value);
    return ec == std::errc{} && ptr == text.data() + text.size() ? value : fallback;
}

std::vector<std::string> Split(std::string_view text, char delimiter)
{
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= text.size())
    {
        const std::size_t next = text.find(delimiter, start);
        if (next == std::string_view::npos)
        {
            parts.emplace_back(text.substr(start));
            break;
        }
        parts.emplace_back(text.substr(start, next - start));
        start = next + 1;
    }
    return parts;
}

uint64_t ParseHexUint64(std::string_view text)
{
    uint64_t value = 0;
    const auto [ptr, ec] = std::from_chars(
        text.data(), text.data() + text.size(), value, 16);
    return ec == std::errc{} && ptr == text.data() + text.size() ? value : 0;
}

AssetId ParseAssetId(std::string_view text)
{
    const std::size_t colon = text.find(':');
    if (colon == std::string_view::npos)
    {
        return AssetId::Invalid();
    }
    const AssetType type = AssetTypeFromString(text.substr(0, colon));
    if (type == AssetType::Unknown)
    {
        return AssetId::Invalid();
    }
    return AssetId{ParseHexUint64(text.substr(colon + 1)), type};
}

} // namespace

std::filesystem::path AssetMetadataStore::GetMetadataPath(const std::filesystem::path& sourcePath)
{
    std::filesystem::path meta = sourcePath;
    meta += ".meta";
    return meta;
}

uint64_t AssetMetadataStore::ComputeHash(const void* data, std::size_t size)
{
    constexpr uint64_t kOffset = 14695981039346656037ULL;
    constexpr uint64_t kPrime = 1099511628211ULL;
    uint64_t hash = kOffset;
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (std::size_t i = 0; i < size; ++i)
    {
        hash ^= bytes[i];
        hash *= kPrime;
    }
    return hash;
}

uint64_t AssetMetadataStore::ComputeHash(const std::filesystem::path& filePath)
{
    const auto bytes = Aether::FileSystem::ReadAllBytes(filePath);
    return ComputeHash(bytes.data(), bytes.size());
}

std::string AssetMetadataStore::ToText(const AssetMetadata& metadata) const
{
    Config::Config config;
    config.Set("Asset.id", metadata.Id.ToString());
    config.Set("Asset.type", std::to_string(static_cast<uint32_t>(metadata.Type)));
    config.Set("Asset.source", metadata.SourcePath);
    config.Set("Asset.imported", metadata.ImportedPath);
    config.Set("Asset.sourceHash", std::to_string(metadata.SourceHash));
    config.Set("Asset.importedHash", std::to_string(metadata.ImportedHash));
    config.Set("Asset.importerVersion", std::to_string(metadata.ImporterVersion));
    config.Set("Asset.lastImportTimestamp", std::to_string(metadata.LastImportTimestamp));

    std::string deps;
    for (std::size_t i = 0; i < metadata.Dependencies.size(); ++i)
    {
        if (i > 0) deps += ',';
        deps += metadata.Dependencies[i].ToString();
    }
    config.Set("Asset.dependencies", deps);

    for (const auto& [key, value] : metadata.Custom)
    {
        config.Set("Custom." + key, value);
    }
    return config.ToText();
}

bool AssetMetadataStore::FromText(std::string_view text, AssetMetadata& outMetadata) const
{
    Config::Config config;
    config.LoadFromText(text);
    AssetMetadata result;
    result.Id = ParseAssetId(config.GetString("Asset.id"));
    result.Type = static_cast<AssetType>(static_cast<uint32_t>(
        ParseUint64(config.GetString("Asset.type", "0"))));
    result.SourcePath = config.GetString("Asset.source");
    result.ImportedPath = config.GetString("Asset.imported");
    result.SourceHash = ParseUint64(config.GetString("Asset.sourceHash", "0"));
    result.ImportedHash = ParseUint64(config.GetString("Asset.importedHash", "0"));
    result.ImporterVersion = ParseInt32(config.GetString("Asset.importerVersion", "0"));
    result.LastImportTimestamp = ParseUint64(config.GetString("Asset.lastImportTimestamp", "0"));

    const std::string deps = config.GetString("Asset.dependencies");
    if (!deps.empty())
    {
        for (const auto& token : Split(deps, ','))
        {
            if (!token.empty())
            {
                result.Dependencies.push_back(ParseAssetId(token));
            }
        }
    }

    for (const auto& key : config.GetKeys())
    {
        if (key.rfind("Custom.", 0) == 0)
        {
            result.Custom[key.substr(7)] = config.GetString(key);
        }
    }
    outMetadata = std::move(result);
    return outMetadata.IsValid();
}

bool AssetMetadataStore::Save(const std::filesystem::path& metaPath,
    const AssetMetadata& metadata) const
{
    if (!metadata.IsValid())
    {
        return false;
    }
    if (metaPath.has_parent_path())
    {
        Aether::FileSystem::EnsureDirectory(metaPath.parent_path());
    }
    std::ofstream file(metaPath, std::ios::trunc);
    if (!file)
    {
        return false;
    }
    file << ToText(metadata);
    return static_cast<bool>(file);
}

bool AssetMetadataStore::Load(const std::filesystem::path& metaPath,
    AssetMetadata& outMetadata) const
{
    std::ifstream file(metaPath);
    if (!file)
    {
        return false;
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return FromText(buffer.str(), outMetadata);
}

bool AssetMetadataStore::LoadForSource(const std::filesystem::path& sourcePath,
    AssetMetadata& outMetadata) const
{
    return Load(GetMetadataPath(sourcePath), outMetadata);
}

bool AssetMetadataStore::SaveForSource(const std::filesystem::path& sourcePath,
    const AssetMetadata& metadata) const
{
    return Save(GetMetadataPath(sourcePath), metadata);
}

} // namespace Aether::Resource
