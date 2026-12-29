// Stage 12 OW-020: AssetCompiler command-line front end for the engine asset
// baking pipeline (deterministic artifact + FNV-1a manifest).
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "Resource/Baking/BakedChecksum.h"
#include "Tools/AssetCompiler/AssetCompiler.h"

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
        std::cout << "Usage: AetherAssetCompiler --source=<Environment.json> "
                     "--out=<BakedDir> [--artifact=<World.bake>] "
                     "[--incremental] [--no-navmesh] [--verify-only]\n"
                     "  Produces a deterministic baked artifact and FNV-1a "
                     "baked_manifest.json; always verifies the output.\n";
        return args.empty() ? 1 : 0;
    }
    const auto outArg = OptionValue(args, "out");
    if (outArg.empty())
    {
        std::cerr << "--out is required\n";
        return 1;
    }
    const fs::path outDir = fs::path(outArg);
    std::string error;
    if (HasFlag(args, "verify-only"))
    {
        if (Aether::Tools::AssetCompiler::Verify(outDir, error))
        {
            std::cout << "VERIFIED " << outDir.generic_string() << "\n";
            return 0;
        }
        std::cerr << "Verification failed: " << error << "\n";
        return 1;
    }
    const auto sourceArg = OptionValue(args, "source");
    if (sourceArg.empty())
    {
        std::cerr << "--source is required\n";
        return 1;
    }
    Aether::Tools::CompileOptions options;
    options.SourcePath = fs::path(sourceArg);
    options.OutputDirectory = outDir;
    const auto artifactArg = OptionValue(args, "artifact");
    if (!artifactArg.empty()) options.ArtifactName = artifactArg;
    options.Incremental = HasFlag(args, "incremental");
    options.BakeNavMesh = !HasFlag(args, "no-navmesh");

    Aether::Tools::CompileResult result;
    if (!Aether::Tools::AssetCompiler::Compile(options, result, error))
    {
        std::cerr << "Compilation failed: " << error << "\n";
        return 1;
    }
    if (result.WroteArtifact)
    {
        std::cout << "COMPILED " << result.ArtifactPath.generic_string()
                  << " (" << result.TotalCells << " cells, "
                  << result.BakedCells << " baked, " << result.ReusedCells
                  << " reused, source "
                  << Aether::Resource::Baking::HashToHex(result.SourceHash)
                  << ", VERIFIED)\n";
    }
    else
    {
        std::cout << "UP-TO-DATE " << result.ArtifactPath.generic_string()
                  << " (" << result.ReusedCells << " cells reused, source "
                  << Aether::Resource::Baking::HashToHex(result.SourceHash)
                  << ", VERIFIED)\n";
    }
    return 0;
}
