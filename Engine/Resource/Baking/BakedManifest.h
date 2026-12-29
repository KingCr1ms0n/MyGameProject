#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "Scene/Serialization/Json.h"

namespace Aether::Resource::Baking
{

// FNV-1a manifest alongside baked artifacts, following the same path/bytes/hash
// convention as Tools/GamePackager/manifest.json. Entries are sorted by path.
struct BakedManifestEntry
{
    std::string Path;
    std::string Kind = "baked";
    uint64_t Bytes = 0u;
    uint64_t Hash = 0u;
    uint32_t FormatVersion = 0u;
    uint64_t SourceHash = 0u;
};

class BakedManifest
{
public:
    static constexpr const char* kFileName = "baked_manifest.json";
    static constexpr uint32_t kVersion = 1u;
    static constexpr const char* kArtifactKind = "baked-artifact";

    std::string Project = "AetherWorld";
    uint32_t Version = kVersion;
    uint64_t SourceHash = 0u;
    std::string ArtifactPath;
    std::vector<BakedManifestEntry> Files;

    Scene::Serialization::JsonValue ToJson() const;
    bool SaveToFile(const std::filesystem::path& path, std::string& error) const;
    bool LoadFromFile(const std::filesystem::path& path, std::string& error);
    static bool LoadFromJson(const Scene::Serialization::JsonValue& root,
        BakedManifest& out, std::string& error);

    // Recomputes FNV-1a for every entry and verifies baked artifact internals.
    bool Verify(const std::filesystem::path& rootDir, std::string& error) const;

    static bool HashFile(const std::filesystem::path& path,
        uint64_t& bytes, uint64_t& hash);

    static BakedManifestEntry MakeArtifactEntry(
        const std::filesystem::path& rootDir,
        const std::filesystem::path& artifactPath,
        uint32_t formatVersion,
        uint64_t sourceHash);
};

// Merges baked artifact entries into a GamePackager package manifest and adds
// the "baked" verification block. Returns false when any baked file is missing,
// hash-mismatched or fails internal artifact validation.
bool MergeBakedIntoPackageManifest(
    Scene::Serialization::JsonValue& packageManifest,
    const BakedManifest& baked,
    const std::filesystem::path& packageDir,
    std::string& error);

// Verifies the "baked" block of an existing package manifest.
bool VerifyPackageBakedSection(
    const Scene::Serialization::JsonValue& packageManifest,
    const std::filesystem::path& packageDir,
    std::string& error);

} // namespace Aether::Resource::Baking
