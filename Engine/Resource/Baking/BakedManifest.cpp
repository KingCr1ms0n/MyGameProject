#include "Resource/Baking/BakedManifest.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>

#include "Resource/Baking/BakedArtifactFormat.h"
#include "Resource/Baking/BakedChecksum.h"

namespace Aether::Resource::Baking
{

namespace
{

using Json = Scene::Serialization::JsonValue;

std::string NormalizeRelative(const std::filesystem::path& rootDir,
    const std::filesystem::path& filePath)
{
    std::filesystem::path relative = filePath.is_absolute()
        ? std::filesystem::relative(filePath, rootDir)
        : filePath;
    return relative.lexically_normal().generic_string();
}

} // namespace

bool BakedManifest::HashFile(const std::filesystem::path& path,
    uint64_t& bytes, uint64_t& hash)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        bytes = 0u;
        hash = 0u;
        return false;
    }
    Fnv1aHasher hasher;
    bytes = 0u;
    char buffer[8192];
    while (file.read(buffer, sizeof(buffer)) || file.gcount() > 0)
    {
        const std::streamsize count = file.gcount();
        bytes += static_cast<uint64_t>(count);
        hasher.Update(buffer, static_cast<std::size_t>(count));
    }
    hash = hasher.Value();
    return true;
}

BakedManifestEntry BakedManifest::MakeArtifactEntry(
    const std::filesystem::path& rootDir,
    const std::filesystem::path& artifactPath,
    uint32_t formatVersion,
    uint64_t sourceHash)
{
    BakedManifestEntry entry;
    entry.Path = NormalizeRelative(rootDir, artifactPath);
    entry.Kind = kArtifactKind;
    entry.FormatVersion = formatVersion;
    entry.SourceHash = sourceHash;
    HashFile(artifactPath, entry.Bytes, entry.Hash);
    return entry;
}

Json BakedManifest::ToJson() const
{
    Json root = Json::Object();
    root["format"] = Json("AetherBakedManifest");
    root["version"] = Json(static_cast<double>(Version));
    root["project"] = Json(Project);
    root["sourceHash"] = Json(HashToHex(SourceHash));
    root["artifactPath"] = Json(ArtifactPath);

    Json files = Json::Array();
    uint64_t totalBytes = 0u;
    for (const auto& entry : Files)
    {
        Json item = Json::Object();
        item["path"] = Json(entry.Path);
        item["kind"] = Json(entry.Kind);
        item["bytes"] = Json(static_cast<double>(entry.Bytes));
        item["hash"] = Json(HashToHex(entry.Hash));
        item["formatVersion"] = Json(static_cast<double>(entry.FormatVersion));
        item["sourceHash"] = Json(HashToHex(entry.SourceHash));
        files.PushBack(std::move(item));
        totalBytes += entry.Bytes;
    }
    root["fileCount"] = Json(static_cast<double>(files.Size()));
    root["totalBytes"] = Json(static_cast<double>(totalBytes));
    root["files"] = std::move(files);
    return root;
}

bool BakedManifest::SaveToFile(const std::filesystem::path& path,
    std::string& error) const
{
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file)
    {
        error = "cannot open baked manifest for writing: " + path.string();
        return false;
    }
    file << ToJson().Dump(2) << '\n';
    if (!file)
    {
        error = "failed writing baked manifest: " + path.string();
        return false;
    }
    return true;
}

bool BakedManifest::LoadFromJson(const Json& root, BakedManifest& out, std::string& error)
{
    out = BakedManifest{};
    if (!root.IsObject())
    {
        error = "baked manifest root must be an object";
        return false;
    }
    const Json* format = root.Find("format");
    if (!format || format->AsString() != "AetherBakedManifest")
    {
        error = "unrecognized baked manifest format";
        return false;
    }
    out.Version = root.Find("version") ? root.Find("version")->AsUInt(0u) : 0u;
    if (out.Version != kVersion)
    {
        error = "unsupported baked manifest version";
        return false;
    }
    if (const Json* project = root.Find("project")) out.Project = project->AsString();
    if (const Json* sourceHash = root.Find("sourceHash"))
    {
        out.SourceHash = ParseHex64(sourceHash->AsString());
    }
    if (const Json* artifactPath = root.Find("artifactPath"))
    {
        out.ArtifactPath = artifactPath->AsString();
    }
    const Json* files = root.Find("files");
    if (!files || !files->IsArray())
    {
        error = "baked manifest has no files array";
        return false;
    }
    for (const auto& item : files->GetArray())
    {
        if (!item.IsObject())
        {
            error = "baked manifest file entry is not an object";
            return false;
        }
        const Json* path = item.Find("path");
        const Json* hash = item.Find("hash");
        if (!path || !hash)
        {
            error = "baked manifest entry missing path or hash";
            return false;
        }
        BakedManifestEntry entry;
        entry.Path = path->AsString();
        entry.Kind = item.Find("kind") ? item.Find("kind")->AsString() : "baked";
        entry.Bytes = item.Find("bytes") ? item.Find("bytes")->AsUInt() : 0u;
        entry.Hash = ParseHex64(hash->AsString());
        entry.FormatVersion = item.Find("formatVersion")
            ? item.Find("formatVersion")->AsUInt() : 0u;
        entry.SourceHash = item.Find("sourceHash")
            ? ParseHex64(item.Find("sourceHash")->AsString()) : 0u;
        out.Files.push_back(std::move(entry));
    }
    std::sort(out.Files.begin(), out.Files.end(),
        [](const BakedManifestEntry& a, const BakedManifestEntry& b)
        {
            return a.Path < b.Path;
        });
    return true;
}

bool BakedManifest::LoadFromFile(const std::filesystem::path& path,
    std::string& error)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        error = "cannot open baked manifest: " + path.string();
        return false;
    }
    const std::string text{ std::istreambuf_iterator<char>(file),
                            std::istreambuf_iterator<char>() };
    Json root;
    if (!Json::Parse(text, root, error)) return false;
    return LoadFromJson(root, *this, error);
}

bool BakedManifest::Verify(const std::filesystem::path& rootDir, std::string& error) const
{
    for (const auto& entry : Files)
    {
        const std::filesystem::path target = rootDir / entry.Path;
        uint64_t bytes = 0u, hash = 0u;
        if (!HashFile(target, bytes, hash))
        {
            error = "missing baked manifest file: " + entry.Path;
            return false;
        }
        if (bytes != entry.Bytes || hash != entry.Hash)
        {
            error = "baked manifest checksum mismatch: " + entry.Path;
            return false;
        }
        if (entry.Kind == kArtifactKind)
        {
            std::string artifactError;
            if (!BakedArtifact::VerifyFile(target, artifactError))
            {
                error = "invalid baked artifact " + entry.Path + ": " + artifactError;
                return false;
            }
            BakedArtifact artifact;
            if (!BakedArtifact::DecodeFromFile(target, artifact, artifactError))
            {
                error = artifactError;
                return false;
            }
            if (artifact.SourceHash != entry.SourceHash ||
                artifact.Version != entry.FormatVersion)
            {
                error = "baked artifact version/source hash mismatch: " + entry.Path;
                return false;
            }
        }
    }
    return true;
}

bool MergeBakedIntoPackageManifest(Json& packageManifest,
    const BakedManifest& baked,
    const std::filesystem::path& packageDir,
    std::string& error)
{
    if (!baked.Verify(packageDir, error)) return false;
    const Json* filesNode = packageManifest.Find("files");
    if (!filesNode || !filesNode->IsArray())
    {
        error = "package manifest has no files array";
        return false;
    }
    // JsonValue exposes mutable operator[] and PushBack only, so rebuild the
    // files array while annotating baked entries.
    Json files = Json::Array();
    std::set<std::string> seen;
    for (const Json& existing : filesNode->GetArray())
    {
        const Json* pathNode = existing.IsObject() ? existing.Find("path") : nullptr;
        const BakedManifestEntry* match = nullptr;
        if (pathNode)
        {
            for (const auto& entry : baked.Files)
            {
                if (entry.Path == pathNode->AsString())
                {
                    match = &entry;
                    break;
                }
            }
        }
        if (!match)
        {
            files.PushBack(existing);
            continue;
        }
        const Json* bytesNode = existing.Find("bytes");
        const Json* hashNode = existing.Find("hash");
        if (!bytesNode || !hashNode ||
            bytesNode->AsUInt() != match->Bytes ||
            ParseHex64(hashNode->AsString()) != match->Hash)
        {
            error = "package manifest disagrees with baked manifest: " + match->Path;
            return false;
        }
        Json item = Json::Object();
        item["path"] = Json(match->Path);
        item["bytes"] = Json(static_cast<double>(match->Bytes));
        item["hash"] = Json(HashToHex(match->Hash));
        item["kind"] = Json(match->Kind);
        item["formatVersion"] = Json(static_cast<double>(match->FormatVersion));
        item["sourceHash"] = Json(HashToHex(match->SourceHash));
        files.PushBack(std::move(item));
        seen.insert(match->Path);
    }

    uint64_t totalBytes = 0u;
    for (const auto& entry : baked.Files)
    {
        if (seen.count(entry.Path) != 0u) continue;
        Json item = Json::Object();
        item["path"] = Json(entry.Path);
        item["bytes"] = Json(static_cast<double>(entry.Bytes));
        item["hash"] = Json(HashToHex(entry.Hash));
        item["kind"] = Json(entry.Kind);
        item["formatVersion"] = Json(static_cast<double>(entry.FormatVersion));
        item["sourceHash"] = Json(HashToHex(entry.SourceHash));
        files.PushBack(std::move(item));
        totalBytes += entry.Bytes;
    }
    const std::size_t fileCount = files.Size();
    packageManifest["fileCount"] = Json(static_cast<double>(fileCount));
    packageManifest["files"] = std::move(files);
    if (const Json* existing = packageManifest.Find("totalBytes"))
    {
        packageManifest["totalBytes"] =
            Json(static_cast<double>(existing->AsDouble() + static_cast<double>(totalBytes)));
    }
    Json bakedNode = Json::Object();
    bakedNode["format"] = Json("AetherBakedManifest");
    bakedNode["version"] = Json(static_cast<double>(baked.Version));
    bakedNode["sourceHash"] = Json(HashToHex(baked.SourceHash));
    bakedNode["artifactPath"] = Json(baked.ArtifactPath);
    bakedNode["verified"] = Json(true);
    packageManifest["baked"] = std::move(bakedNode);
    return true;
}

bool VerifyPackageBakedSection(const Json& packageManifest,
    const std::filesystem::path& packageDir,
    std::string& error)
{
    // Opt-in: legacy packages without baked artifacts stay valid.
    const Json* bakedNode = packageManifest.Find("baked");
    if (!bakedNode) return true;
    if (!bakedNode->IsObject())
    {
        error = "invalid baked section in package manifest";
        return false;
    }
    const Json* artifactPathNode = bakedNode->Find("artifactPath");
    if (!artifactPathNode || artifactPathNode->AsString().empty())
    {
        error = "package baked section missing artifactPath";
        return false;
    }
    const std::string relative = artifactPathNode->AsString();
    const std::filesystem::path target = packageDir / relative;
    BakedArtifact artifact;
    if (!BakedArtifact::DecodeFromFile(target, artifact, error)) return false;
    if (artifact.Version != kBakedArtifactVersion)
    {
        error = "unsupported packaged baked artifact version";
        return false;
    }
    if (const Json* hashNode = bakedNode->Find("sourceHash"))
    {
        if (artifact.SourceHash != ParseHex64(hashNode->AsString()))
        {
            error = "packaged baked artifact source hash mismatch";
            return false;
        }
    }
    const Json* files = packageManifest.Find("files");
    if (files && files->IsArray())
    {
        bool listed = false;
        for (const auto& item : files->GetArray())
        {
            if (!item.IsObject() || !item.Find("path")) continue;
            if (item.Find("path")->AsString() != relative) continue;
            uint64_t bytes = 0u, hash = 0u;
            if (!BakedManifest::HashFile(target, bytes, hash) ||
                bytes != item.Find("bytes")->AsUInt() ||
                hash != ParseHex64(item.Find("hash")->AsString()))
            {
                error = "packaged baked artifact manifest checksum mismatch";
                return false;
            }
            listed = true;
            break;
        }
        if (!listed)
        {
            error = "packaged baked artifact missing from manifest files";
            return false;
        }
    }
    return true;
}

} // namespace Aether::Resource::Baking
