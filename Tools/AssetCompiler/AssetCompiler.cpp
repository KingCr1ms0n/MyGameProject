#include "Tools/AssetCompiler/AssetCompiler.h"

#include <algorithm>
#include <system_error>

#include "Resource/Baking/BakedArtifactFormat.h"
#include "Resource/Baking/BakedManifest.h"
#include "Tools/WorldBaker/EnvironmentSourceAdapter.h"
#include "Tools/WorldBaker/WorldBaker.h"

namespace Aether::Tools
{

bool AssetCompiler::Verify(const std::filesystem::path& outputDirectory,
    std::string& error)
{
    const auto manifestPath = outputDirectory / "baked_manifest.json";
    Resource::Baking::BakedManifest manifest;
    if (!manifest.LoadFromFile(manifestPath, error)) return false;
    return manifest.Verify(outputDirectory, error);
}

bool AssetCompiler::Compile(const CompileOptions& options,
    CompileResult& result, std::string& error)
{
    result = CompileResult{};
    if (options.SourcePath.empty() || options.OutputDirectory.empty())
    {
        error = "AssetCompiler requires both source path and output directory";
        return false;
    }
    const auto artifactPath = options.OutputDirectory / options.ArtifactName;
    const auto manifestPath = options.OutputDirectory / "baked_manifest.json";
    result.ArtifactPath = artifactPath;
    result.ManifestPath = manifestPath;

    BakeSourceSet sources;
    if (!EnvironmentSourceAdapter::LoadFromFile(options.SourcePath, sources, error))
    {
        return false;
    }
    sources.BakeNavMesh = options.BakeNavMesh;
    const uint64_t expectedSourceHash = WorldBaker::ComputeSourceHash(sources);
    result.SourceHash = expectedSourceHash;

    Resource::Baking::BakedManifest previousManifest;
    const bool hasPreviousManifest =
        previousManifest.LoadFromFile(manifestPath, error);
    if (hasPreviousManifest)
    {
        error.clear();
    }
    if (options.Incremental && hasPreviousManifest &&
        previousManifest.SourceHash == expectedSourceHash &&
        previousManifest.Verify(options.OutputDirectory, error))
    {
        Resource::Baking::BakedArtifact existing;
        if (!Resource::Baking::BakedArtifact::DecodeFromFile(
            artifactPath, existing, error))
        {
            return false;
        }
        result.TotalCells = static_cast<uint32_t>(existing.Cells.size());
        result.ReusedCells = result.TotalCells;
        result.WroteArtifact = false;
        result.Verified = true;
        return true;
    }

    BakeOptions bakeOptions;
    bakeOptions.Incremental = options.Incremental;
    bakeOptions.PreviousArtifact = artifactPath;

    Resource::Baking::BakedArtifact artifact;
    BakeStats stats;
    if (!WorldBaker::Bake(sources, artifact, stats, error, bakeOptions))
    {
        return false;
    }
    result.TotalCells = stats.TotalCells;
    result.BakedCells = stats.BakedCells;
    result.ReusedCells = stats.ReusedCells;
    result.SourceHash = stats.SourceHash;

    bool wrote = false;
    if (!stats.ReusedAll || !std::filesystem::is_regular_file(artifactPath))
    {
        std::error_code ec;
        std::filesystem::create_directories(options.OutputDirectory, ec);
        if (!artifact.EncodeToFile(artifactPath))
        {
            error = "cannot write baked artifact: " + artifactPath.string();
            return false;
        }
        wrote = true;
    }
    result.WroteArtifact = wrote;

    Resource::Baking::BakedManifest manifest;
    manifest.Project = "AetherWorld";
    manifest.SourceHash = stats.SourceHash;
    manifest.ArtifactPath = options.ArtifactName;
    manifest.Files.push_back(Resource::Baking::BakedManifest::MakeArtifactEntry(
        options.OutputDirectory, artifactPath, artifact.Version, stats.SourceHash));
    std::sort(manifest.Files.begin(), manifest.Files.end(),
        [](const auto& a, const auto& b)
        {
            return a.Path < b.Path;
        });
    if (!manifest.SaveToFile(manifestPath, error)) return false;
    if (!manifest.Verify(options.OutputDirectory, error)) return false;
    result.Verified = true;
    return true;
}

} // namespace Aether::Tools
