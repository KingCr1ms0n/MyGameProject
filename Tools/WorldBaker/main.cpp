// Stage 12 OW-020: offline world baker for terrain, vegetation, roads and
// navmesh tiles, writing deterministic FNV-1a verified baked artifacts.
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "Resource/Baking/BakedArtifactFormat.h"
#include "Resource/Baking/BakedChecksum.h"
#include "Resource/Baking/BakedManifest.h"
#include "Tools/WorldBaker/EnvironmentSourceAdapter.h"
#include "Tools/WorldBaker/WorldBaker.h"

namespace fs = std::filesystem;

namespace
{

std::vector<std::string> ParseArgs(int argc, char* argv[])
{
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);
    return args;
}

std::string OptionValue(const std::vector<std::string>& args, const std::string& name)
{
    const std::string prefix = "--" + name + "=";
    for (const auto& arg : args)
    {
        if (arg.rfind(prefix, 0u) == 0u) return arg.substr(prefix.size());
    }
    return {};
}

bool HasFlag(const std::vector<std::string>& args, const std::string& name)
{
    for (const auto& arg : args)
    {
        if (arg == "--" + name) return true;
    }
    return false;
}

} // namespace

int main(int argc, char* argv[])
{
    const auto args = ParseArgs(argc, argv);
    if (HasFlag(args, "help") || args.empty())
    {
        std::cout << "Usage: AetherWorldBaker --document=<Environment.json> "
                     "--out=<World.bake> [--manifest=<baked_manifest.json>] "
                     "[--incremental] [--no-navmesh] [--verify-only]\n"
                     "  Writes a deterministic, versioned, FNV-1a verified baked "
                     "world artifact and optional baked manifest.\n";
        return args.empty() ? 1 : 0;
    }
    const std::string documentArg = OptionValue(args, "document");
    const std::string outArg = OptionValue(args, "out");
    if (documentArg.empty() || outArg.empty())
    {
        std::cerr << "Both --document and --out are required\n";
        return 1;
    }
    const fs::path documentPath = fs::path(documentArg);
    const fs::path artifactPath = fs::path(outArg);
    const fs::path manifestPath = OptionValue(args, "manifest").empty()
        ? artifactPath.parent_path() / "baked_manifest.json"
        : fs::path(OptionValue(args, "manifest"));

    if (HasFlag(args, "verify-only"))
    {
        std::string error;
        if (Aether::Resource::Baking::BakedArtifact::VerifyFile(artifactPath, error))
        {
            std::cout << "VERIFIED " << artifactPath.generic_string() << "\n";
            return 0;
        }
        std::cerr << "Verification failed: " << error << "\n";
        return 1;
    }

    Aether::Tools::BakeSourceSet sources;
    std::string error;
    if (!Aether::Tools::EnvironmentSourceAdapter::LoadFromFile(
        documentPath, sources, error))
    {
        std::cerr << "Cannot load environment document: " << error << "\n";
        return 1;
    }
    if (HasFlag(args, "no-navmesh")) sources.BakeNavMesh = false;

    Aether::Tools::BakeOptions options;
    options.Incremental = HasFlag(args, "incremental");
    options.PreviousArtifact = artifactPath;

    Aether::Resource::Baking::BakedArtifact artifact;
    Aether::Tools::BakeStats stats;
    if (!Aether::Tools::WorldBaker::Bake(sources, artifact, stats, error, options))
    {
        std::cerr << "Bake failed: " << error << "\n";
        return 1;
    }

    bool wrote = false;
    if (!stats.ReusedAll)
    {
        std::error_code ec;
        if (!artifactPath.parent_path().empty())
        {
            fs::create_directories(artifactPath.parent_path(), ec);
        }
        if (!artifact.EncodeToFile(artifactPath))
        {
            std::cerr << "Cannot write baked artifact: " << artifactPath.string() << "\n";
            return 1;
        }
        wrote = true;
    }
    else if (!fs::is_regular_file(artifactPath))
    {
        if (!artifact.EncodeToFile(artifactPath))
        {
            std::cerr << "Cannot write baked artifact: " << artifactPath.string() << "\n";
            return 1;
        }
        wrote = true;
    }

    Aether::Resource::Baking::BakedManifest manifest;
    manifest.Project = "AetherWorld";
    manifest.SourceHash = stats.SourceHash;
    manifest.ArtifactPath = artifactPath.filename().generic_string();
    manifest.Files.push_back(Aether::Resource::Baking::BakedManifest::MakeArtifactEntry(
        artifactPath.parent_path(), artifactPath, artifact.Version, stats.SourceHash));
    if (!manifest.SaveToFile(manifestPath, error))
    {
        std::cerr << "Cannot write baked manifest: " << error << "\n";
        return 1;
    }
    if (!manifest.Verify(artifactPath.parent_path(), error))
    {
        std::cerr << "Baked manifest verification failed: " << error << "\n";
        return 1;
    }
    if (wrote)
    {
        std::cout << "BAKED " << artifactPath.generic_string()
                  << " (" << stats.TotalCells << " cells, "
                  << stats.BakedCells << " baked, " << stats.ReusedCells
                  << " reused, source " << Aether::Resource::Baking::HashToHex(stats.SourceHash)
                  << ")\n";
    }
    else
    {
        std::cout << "UP-TO-DATE " << artifactPath.generic_string()
                  << " (" << stats.ReusedCells << " cells reused, source "
                  << Aether::Resource::Baking::HashToHex(stats.SourceHash) << ")\n";
    }
    return 0;
}
