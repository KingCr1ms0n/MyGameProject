#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace Aether::Tools
{

struct CompileOptions
{
    std::filesystem::path SourcePath;   // Editor environment document JSON
    std::filesystem::path OutputDirectory;
    std::string ArtifactName = "World.bake";
    bool Incremental = false;
    bool BakeNavMesh = true;
};

struct CompileResult
{
    uint64_t SourceHash = 0u;
    uint32_t TotalCells = 0u;
    uint32_t BakedCells = 0u;
    uint32_t ReusedCells = 0u;
    bool WroteArtifact = false;
    bool Verified = false;
    std::filesystem::path ArtifactPath;
    std::filesystem::path ManifestPath;
};

// OW-020 AssetCompiler: compiles authored environment sources into a
// deterministic baked artifact plus an FNV-1a verified baked manifest.
class AssetCompiler
{
public:
    static bool Compile(const CompileOptions& options,
        CompileResult& result, std::string& error);

    static bool Verify(const std::filesystem::path& outputDirectory,
        std::string& error);
};

} // namespace Aether::Tools
