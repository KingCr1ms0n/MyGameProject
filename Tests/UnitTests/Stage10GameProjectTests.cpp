#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <windows.h>

#include "Game/GameConfig.h"
#include "Game/GameProject.h"

namespace
{

using namespace Aether::Game;

std::filesystem::path TempDir()
{
    const std::filesystem::path dir = std::filesystem::path(AETHER_TEST_TEMP_DIR) / "Stage10";
    std::filesystem::create_directories(dir);
    return dir;
}

} // namespace

TEST(Stage10GameProject, ConfigDefaultsAndCommandLineOverrides)
{
    GameConfig config;
    EXPECT_EQ(config.Window.Width, 1280);
    EXPECT_EQ(config.Window.Height, 720);
    EXPECT_TRUE(config.Render.DeferredEnabled);
    EXPECT_FLOAT_EQ(config.Physics.GravityY, -9.81f);

    EXPECT_TRUE(config.ApplyCommandLineOverrides(
        "AetherRuntime.exe --width=1920 --height=1080 --exposure=1.25 --title=CustomGame"));
    EXPECT_EQ(config.Window.Width, 1920);
    EXPECT_EQ(config.Window.Height, 1080);
    EXPECT_FLOAT_EQ(config.Render.Exposure, 1.25f);
    EXPECT_EQ(config.Window.Title, "CustomGame");

    EXPECT_FALSE(config.ApplyCommandLineOverrides("AetherRuntime.exe --unknown=1"));
}

TEST(Stage10GameProject, InputActionMapNamesAndDefaults)
{
    InputActionMap map;
    EXPECT_EQ(map.KeyCode("MoveForward"), static_cast<uint32_t>('W'));
    EXPECT_EQ(map.KeyCode("Interact"), static_cast<uint32_t>('F'));
    EXPECT_EQ(map.KeyCode("Pause"), VK_ESCAPE);
    EXPECT_EQ(map.KeyFromName("Space"), VK_SPACE);
    EXPECT_EQ(map.KeyFromName("Mouse0"), InputActionMap::kMouseBase);
    EXPECT_EQ(map.KeyFromName("Mouse1"), InputActionMap::kMouseBase + 1);
    EXPECT_EQ(map.KeyFromName("NotAKey"), 0u);
    EXPECT_EQ(map.NameFromKey(map.KeyFromName("LeftShift")), "LeftShift");

    map.Set("Interact", "E");
    EXPECT_EQ(map.KeyCode("Interact"), static_cast<uint32_t>('E'));
    map.Set("Invalid", "NoSuchKey");
    EXPECT_FALSE(map.Has("Invalid"));
}

TEST(Stage10GameProject, SaveLoadAndPathResolution)
{
    const std::filesystem::path root = TempDir() / "SampleGame";
    std::filesystem::create_directories(root / "Content/Scenes");
    std::filesystem::create_directories(root / "Content/Scripts");

    GameProject project;
    project.Name = "SampleGame";
    project.Version = "1.2.3";
    project.ContentDirectory = "Content";
    project.ScenePath = "Scenes/Intro.scene.json";
    project.ShaderDirectory = "Shaders";
    project.Scripts = { "Content/Scripts/Intro.lua" };
    project.Settings.Window.Title = "Sample Title";
    project.Settings.Window.Width = 1600;
    project.Settings.Render.BloomEnabled = false;
    project.Settings.Render.Exposure = 1.1f;
    project.Settings.Physics.GravityY = -4.5f;
    project.Settings.Input.Set("Interact", "E");
    project.Settings.Properties["GameTitle"] = "Sample";

    std::string error;
    const auto file = root / "GameProject.json";
    ASSERT_TRUE(project.SaveToFile(file, error)) << error;

    GameProject loaded;
    ASSERT_TRUE(GameProject::LoadFromFile(file, loaded, error)) << error;
    EXPECT_EQ(loaded.Name, "SampleGame");
    EXPECT_EQ(loaded.Version, "1.2.3");
    EXPECT_EQ(loaded.RootDirectory, root);
    EXPECT_EQ(loaded.ResolveContentPath(), root / "Content");
    EXPECT_EQ(loaded.ResolveSceneFile(), root / "Content/Scenes/Intro.scene.json");
    EXPECT_EQ(loaded.ResolveShaderDirectory(), root / "Shaders");
    EXPECT_EQ(loaded.ResolveScriptFile("Content/Scripts/Intro.lua"),
              root / "Content/Scripts/Intro.lua");
    EXPECT_EQ(loaded.Settings.Window.Title, "Sample Title");
    EXPECT_EQ(loaded.Settings.Window.Width, 1600);
    EXPECT_FALSE(loaded.Settings.Render.BloomEnabled);
    EXPECT_FLOAT_EQ(loaded.Settings.Render.Exposure, 1.1f);
    EXPECT_FLOAT_EQ(loaded.Settings.Physics.GravityY, -4.5f);
    EXPECT_EQ(loaded.Settings.Input.KeyCode("Interact"), static_cast<uint32_t>('E'));
    EXPECT_EQ(loaded.Settings.Properties.at("GameTitle"), "Sample");
    ASSERT_EQ(loaded.Scripts.size(), 1u);
    EXPECT_EQ(loaded.Scripts[0], "Content/Scripts/Intro.lua");
}

TEST(Stage10GameProject, FindProjectFileSearchesParents)
{
    const std::filesystem::path root = TempDir() / "FindMe";
    std::filesystem::create_directories(root / "a/b/c");
    {
        std::ofstream file(root / "GameProject.json", std::ios::binary);
        file << "{\"name\":\"Found\"}\n";
    }
    EXPECT_EQ(GameProject::FindProjectFile(root / "a/b/c"),
              root / "GameProject.json");
    EXPECT_EQ(GameProject::FindProjectFile(root / "a", root / "elsewhere").filename(),
              std::filesystem::path("GameProject.json"));
}

TEST(Stage10GameProject, RejectsMalformedProjectJson)
{
    const std::filesystem::path file = TempDir() / "Broken.project.json";
    {
        std::ofstream out(file, std::ios::binary);
        out << "{ not valid json\n";
    }
    GameProject project;
    std::string error;
    EXPECT_FALSE(GameProject::LoadFromFile(file, project, error));
    EXPECT_FALSE(error.empty());
}
