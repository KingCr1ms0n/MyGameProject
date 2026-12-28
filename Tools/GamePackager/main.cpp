// Stage 10 game packager: assembles a self-contained runnable game directory
// that does not depend on the Editor, the source tree or build-time paths.
#include <windows.h>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "Core/Logging/Log.h"
#include "Game/GameProject.h"
#include "Scene/Serialization/Json.h"

namespace fs = std::filesystem;
using Json = Aether::Scene::Serialization::JsonValue;

namespace
{

std::vector<std::string> ParseArgs(int argc, char* argv[])
{
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i)
    {
        args.emplace_back(argv[i]);
    }
    return args;
}

std::string OptionValue(const std::vector<std::string>& args, const std::string& name)
{
    const std::string prefix = "--" + name + "=";
    for (const auto& arg : args)
    {
        if (arg.rfind(prefix, 0) == 0)
        {
            return arg.substr(prefix.size());
        }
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

std::string HashFile(const fs::path& path, uint64_t& bytes)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        bytes = 0;
        return {};
    }
    uint64_t hash = 0xcbf29ce484222325ull;
    bytes = 0;
    char buffer[8192];
    while (file.read(buffer, sizeof(buffer)) || file.gcount() > 0)
    {
        const std::streamsize count = file.gcount();
        bytes += static_cast<uint64_t>(count);
        for (std::streamsize i = 0; i < count; ++i)
        {
            hash ^= static_cast<uint8_t>(buffer[i]);
            hash *= 0x100000001b3ull;
        }
    }
    std::ostringstream oss;
    oss << std::hex << std::setw(16) << std::setfill('0') << hash;
    return oss.str();
}

fs::path FindRuntimeExecutable(const std::string& explicitPath, const fs::path& packagerDir)
{
    if (!explicitPath.empty())
    {
        return fs::path(explicitPath);
    }
    const std::vector<fs::path> candidates = {
        packagerDir / "AetherRuntime.exe",
        packagerDir.parent_path() / "Debug" / "AetherRuntime.exe",
        packagerDir.parent_path() / "Release" / "AetherRuntime.exe",
        fs::current_path() / "AetherRuntime.exe"
    };
    for (const auto& candidate : candidates)
    {
        if (fs::is_regular_file(candidate))
        {
            return candidate;
        }
    }
    return {};
}

fs::path FindShaderSource(const std::string& explicitPath, const fs::path& exeDir,
                          const fs::path& projectRoot)
{
    if (!explicitPath.empty())
    {
        return fs::path(explicitPath);
    }
    const std::vector<fs::path> candidates = {
        exeDir.parent_path() / "Shaders",
        exeDir / "Shaders",
        projectRoot / "Engine/Renderer/Shaders"
    };
    for (const auto& candidate : candidates)
    {
        if (fs::is_directory(candidate) && fs::is_regular_file(candidate / "Basic.hlsl"))
        {
            return candidate;
        }
    }
    return {};
}

fs::path FindDxcDll(const std::string& explicitPath)
{
    if (!explicitPath.empty()) return fs::path(explicitPath);
#ifdef AETHER_DXC_DLL_PATH
    return fs::path(AETHER_DXC_DLL_PATH);
#else
    return {};
#endif
}

bool VerifyPackage(const fs::path& outDir)
{
    const fs::path manifestPath = outDir / "manifest.json";
    if (!fs::is_regular_file(outDir / "GameProject.json") ||
        !fs::is_regular_file(outDir / "AetherRuntime.exe") ||
        !fs::is_regular_file(manifestPath))
    {
        std::cerr << "Package is missing GameProject.json, AetherRuntime.exe or manifest.json\n";
        return false;
    }
    std::ifstream file(manifestPath, std::ios::binary);
    const std::string text{ std::istreambuf_iterator<char>(file),
                            std::istreambuf_iterator<char>() };
    Json manifest;
    std::string error;
    if (!Json::Parse(text, manifest, error) || !manifest.IsObject())
    {
        std::cerr << "Invalid manifest: " << error << "\n";
        return false;
    }
    const Json* files = manifest.Find("files");
    if (!files || !files->IsArray())
    {
        std::cerr << "Manifest has no files array\n";
        return false;
    }
    int checked = 0;
    for (const Json& entry : files->GetArray())
    {
        const std::string relative = entry.Find("path")->AsString();
        const uint64_t expectedBytes = entry.Find("bytes")->AsUInt();
        const std::string expectedHash = entry.Find("hash")->AsString();
        const fs::path target = outDir / relative;
        uint64_t actualBytes = 0;
        const std::string actualHash = HashFile(target, actualBytes);
        if (actualHash != expectedHash || actualBytes != expectedBytes)
        {
            std::cerr << "Mismatch for " << relative << " (bytes " << actualBytes
                      << " vs " << expectedBytes << ")\n";
            return false;
        }
        ++checked;
    }
    Aether::Game::GameProject project;
    if (!Aether::Game::GameProject::LoadFromFile(outDir / "GameProject.json", project, error))
    {
        std::cerr << "Cannot load packaged project: " << error << "\n";
        return false;
    }
    if (!fs::is_regular_file(project.ResolveSceneFile()))
    {
        std::cerr << "Packaged scene is missing: " << project.ResolveSceneFile() << "\n";
        return false;
    }
    for (const auto& script : project.Scripts)
    {
        if (!fs::is_regular_file(project.ResolveScriptFile(script)))
        {
            std::cerr << "Packaged script is missing: " << script << "\n";
            return false;
        }
    }
    std::cout << "VERIFIED " << outDir.generic_string() << " (" << checked
              << " files, project '" << project.Name << "')\n";
    return true;
}

} // namespace

int main(int argc, char* argv[])
{
    const auto args = ParseArgs(argc, argv);
    if (HasFlag(args, "help") || args.empty())
    {
        std::cout << "Usage: AetherGamePackager --project=<GameProject.json> "
                     "--out=<PackageDir> [--exe=<AetherRuntime.exe>] "
                     "[--shaders=<ShadersDir>] [--dxc=<dxcompiler.dll>] [--verify-only]\n"
                     "  Packaging always verifies the generated manifest; "
                     "--verify-only checks an existing package without repackaging.\n";
        return args.empty() ? 1 : 0;
    }
    const std::string projectArg = OptionValue(args, "project");
    const std::string outArg = OptionValue(args, "out");
    if (projectArg.empty() || outArg.empty())
    {
        std::cerr << "Both --project and --out are required\n";
        return 1;
    }
    const fs::path projectFile = fs::path(projectArg);
    const fs::path outDir = fs::path(outArg);
    if (HasFlag(args, "verify-only"))
    {
        return VerifyPackage(outDir) ? 0 : 1;
    }

    char modulePath[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, modulePath, MAX_PATH);
    const fs::path packagerDir = fs::path(modulePath).parent_path();

    Aether::Game::GameProject project;
    std::string error;
    if (!Aether::Game::GameProject::LoadFromFile(projectFile, project, error))
    {
        std::cerr << "Failed to load project: " << error << "\n";
        return 1;
    }
    const fs::path sceneFile = project.ResolveSceneFile();
    if (!fs::is_regular_file(sceneFile))
    {
        std::cerr << "Scene file not found: " << sceneFile << "\n";
        return 1;
    }
    for (const auto& script : project.Scripts)
    {
        if (!fs::is_regular_file(project.ResolveScriptFile(script)))
        {
            std::cerr << "Script file not found: " << script << "\n";
            return 1;
        }
    }
    const fs::path runtimeExe = FindRuntimeExecutable(OptionValue(args, "exe"), packagerDir);
    if (runtimeExe.empty())
    {
        std::cerr << "AetherRuntime.exe not found; pass --exe=<path>\n";
        return 1;
    }
    const fs::path shaderSource = FindShaderSource(
        OptionValue(args, "shaders"), packagerDir, project.RootDirectory);
    if (shaderSource.empty())
    {
        std::cerr << "Shaders directory not found; pass --shaders=<path>\n";
        return 1;
    }

    std::error_code ec;
    fs::create_directories(outDir, ec);
    if (ec)
    {
        std::cerr << "Cannot create output directory: " << ec.message() << "\n";
        return 1;
    }
    // Clean previous payload while keeping the output directory itself.
    for (const auto& entry : fs::directory_iterator(outDir))
    {
        fs::remove_all(entry.path(), ec);
        if (ec)
        {
            std::cerr << "Cannot remove stale package entry: " << ec.message() << "\n";
            return 1;
        }
    }

    fs::copy_file(runtimeExe, outDir / "AetherRuntime.exe",
                  fs::copy_options::overwrite_existing, ec);
    if (ec)
    {
        std::cerr << "Cannot copy runtime executable: " << ec.message() << "\n";
        return 1;
    }
    const fs::path dxcDll = FindDxcDll(OptionValue(args, "dxc"));
    if (!dxcDll.empty() && fs::is_regular_file(dxcDll))
    {
        fs::copy_file(dxcDll, outDir / "dxcompiler.dll",
                      fs::copy_options::overwrite_existing, ec);
        if (ec)
        {
            std::cerr << "Cannot copy dxcompiler.dll: " << ec.message() << "\n";
            return 1;
        }
        const fs::path dxilDll = dxcDll.parent_path() / "dxil.dll";
        if (fs::is_regular_file(dxilDll))
        {
            fs::copy_file(dxilDll, outDir / "dxil.dll",
                          fs::copy_options::overwrite_existing, ec);
            if (ec)
            {
                std::cerr << "Cannot copy dxil.dll: " << ec.message() << "\n";
                return 1;
            }
        }
    }
    fs::copy(shaderSource, outDir / "Shaders",
             fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    if (ec)
    {
        std::cerr << "Cannot copy shaders: " << ec.message() << "\n";
        return 1;
    }
    const fs::path contentSource = project.ResolveContentPath();
    if (!fs::is_directory(contentSource))
    {
        std::cerr << "Content directory not found: " << contentSource << "\n";
        return 1;
    }
    fs::copy(contentSource, outDir / "Content",
             fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    if (ec)
    {
        std::cerr << "Cannot copy content: " << ec.message() << "\n";
        return 1;
    }

    // Rewrite the project descriptor with package-relative paths and a shader
    // root so the packaged Runtime never needs the original source tree.
    Aether::Game::GameProject packaged = project;
    packaged.RootDirectory = outDir;
    packaged.ContentDirectory = "Content";
    packaged.ShaderDirectory = "Shaders";
    if (!packaged.SaveToFile(outDir / "GameProject.json", error))
    {
        std::cerr << "Cannot write packaged project: " << error << "\n";
        return 1;
    }

    {
        std::ofstream readme(outDir / "README.txt", std::ios::binary | std::ios::trunc);
        readme << "AetherEngine Game Package\n"
               << "Project: " << project.Name << " (v" << project.Version << ")\n"
               << "Run AetherRuntime.exe directly; no Editor or source tree is required.\n"
               << "Command line overrides: --width=N --height=N --exposure=N --scene=<path>\n";
    }

    Json manifest = Json::Object();
    manifest["project"] = Json(project.Name);
    manifest["version"] = Json(project.Version);
    manifest["scene"] = Json(project.ScenePath.generic_string());
    Json files = Json::Array();
    uint64_t totalBytes = 0;
    for (const auto& entry : fs::recursive_directory_iterator(outDir))
    {
        if (!entry.is_regular_file() || entry.path().filename() == "manifest.json")
        {
            continue;
        }
        uint64_t bytes = 0;
        const std::string hash = HashFile(entry.path(), bytes);
        totalBytes += bytes;
        Json item = Json::Object();
        item["path"] = Json(fs::relative(entry.path(), outDir).generic_string());
        item["bytes"] = Json(static_cast<double>(bytes));
        item["hash"] = Json(hash);
        files.PushBack(item);
    }
    manifest["fileCount"] = Json(static_cast<double>(files.Size()));
    manifest["totalBytes"] = Json(static_cast<double>(totalBytes));
    manifest["files"] = files;
    {
        std::ofstream manifestFile(outDir / "manifest.json", std::ios::binary | std::ios::trunc);
        manifestFile << manifest.Dump(2) << '\n';
        if (!manifestFile)
        {
            std::cerr << "Cannot write manifest.json\n";
            return 1;
        }
    }

    std::cout << "PACKAGED " << outDir.generic_string() << " (" << files.Size()
              << " files, " << totalBytes << " bytes, project '" << project.Name << "')\n";
    return VerifyPackage(outDir) ? 0 : 1;
}
