#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "Game/GameConfig.h"

namespace Aether::Game
{

// Data-driven descriptor for a standalone game project. A GameProject.json
// lives alongside (or above) the runnable game content and is the single
// source of truth for Runtime scene loading, config, input and scripts.
class GameProject
{
public:
    std::string Name = "AetherGame";
    std::string Version = "0.1.0";
    std::string Description;
    std::filesystem::path RootDirectory;
    std::filesystem::path ContentDirectory = "Content";
    std::filesystem::path ScenePath = "Scenes/ManorEstate.scene.json";
    std::filesystem::path ShaderDirectory;
    std::vector<std::string> Scripts;
    GameConfig Settings;

    std::filesystem::path ResolveContentPath() const;
    std::filesystem::path ResolveSceneFile() const;
    std::filesystem::path ResolveScriptFile(std::string_view script) const;
    std::filesystem::path ResolveShaderDirectory() const;

    static bool LoadFromFile(
        const std::filesystem::path& path, GameProject& out, std::string& error);
    bool SaveToFile(const std::filesystem::path& path, std::string& error) const;

    // Searches startDir, executable directory and their ancestors for
    // GameProject.json (or *.project.json). Returns an empty path if not found.
    static std::filesystem::path FindProjectFile(
        const std::filesystem::path& startDir,
        const std::filesystem::path& exeDir = {});
};

} // namespace Aether::Game
