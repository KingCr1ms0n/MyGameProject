#include "Game/GameProject.h"

#include <fstream>
#include <iterator>
#include <sstream>

namespace Aether::Game
{

namespace
{

using Json = Scene::Serialization::JsonValue;

std::filesystem::path ResolveRelative(
    const std::filesystem::path& root, const std::filesystem::path& value)
{
    if (value.is_absolute())
    {
        return value;
    }
    return root / value;
}

std::filesystem::path FindInDirectory(const std::filesystem::path& dir)
{
    if (dir.empty())
    {
        return {};
    }
    const auto direct = dir / "GameProject.json";
    if (std::filesystem::is_regular_file(direct))
    {
        return direct;
    }
    if (std::filesystem::is_directory(dir))
    {
        for (const auto& entry : std::filesystem::directory_iterator(dir))
        {
            if (entry.is_regular_file() &&
                entry.path().extension() == ".project.json")
            {
                return entry.path();
            }
        }
    }
    return {};
}

} // namespace

std::filesystem::path GameProject::ResolveContentPath() const
{
    return ResolveRelative(RootDirectory, ContentDirectory);
}

std::filesystem::path GameProject::ResolveSceneFile() const
{
    return ResolveRelative(ResolveContentPath(), ScenePath);
}

std::filesystem::path GameProject::ResolveScriptFile(std::string_view script) const
{
    return ResolveRelative(RootDirectory, std::filesystem::path(script));
}

std::filesystem::path GameProject::ResolveShaderDirectory() const
{
    return ShaderDirectory.empty()
        ? std::filesystem::path{}
        : ResolveRelative(RootDirectory, ShaderDirectory);
}

bool GameProject::LoadFromFile(
    const std::filesystem::path& path, GameProject& out, std::string& error)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        error = "Cannot open game project file: " + path.string();
        return false;
    }
    const std::string text{ std::istreambuf_iterator<char>(file),
                            std::istreambuf_iterator<char>() };
    Json root;
    if (!Json::Parse(text, root, error) || !root.IsObject())
    {
        error = "Invalid game project JSON: " + error;
        return false;
    }

    GameProject project;
    project.RootDirectory = path.parent_path().empty()
        ? std::filesystem::current_path() : path.parent_path();
    if (const Json* value = root.Find("name"); value && value->IsString())
    {
        project.Name = value->AsString();
    }
    if (const Json* value = root.Find("version"); value && value->IsString())
    {
        project.Version = value->AsString();
    }
    if (const Json* value = root.Find("description"); value && value->IsString())
    {
        project.Description = value->AsString();
    }
    if (const Json* value = root.Find("contentDirectory"); value && value->IsString())
    {
        project.ContentDirectory = value->AsString();
    }
    if (const Json* value = root.Find("scene"); value && value->IsString())
    {
        project.ScenePath = value->AsString();
    }
    if (const Json* value = root.Find("shaderDirectory"); value && value->IsString())
    {
        project.ShaderDirectory = value->AsString();
    }
    if (const Json* value = root.Find("scripts"); value && value->IsArray())
    {
        for (const Json& item : value->GetArray())
        {
            if (item.IsString() && !item.AsString().empty())
            {
                project.Scripts.push_back(item.AsString());
            }
        }
    }
    project.Settings.Load(root);
    out = std::move(project);
    return true;
}

bool GameProject::SaveToFile(const std::filesystem::path& path, std::string& error) const
{
    Json root = Settings.ToJson();
    root["name"] = Json(Name);
    root["version"] = Json(Version);
    root["description"] = Json(Description);
    root["contentDirectory"] = Json(ContentDirectory.generic_string());
    root["scene"] = Json(ScenePath.generic_string());
    if (!ShaderDirectory.empty())
    {
        root["shaderDirectory"] = Json(ShaderDirectory.generic_string());
    }
    Json scripts = Json::Array();
    for (const std::string& script : Scripts)
    {
        scripts.PushBack(Json(script));
    }
    root["scripts"] = scripts;

    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec)
    {
        error = "Cannot create directory for game project: " + ec.message();
        return false;
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file)
    {
        error = "Cannot write game project file: " + path.string();
        return false;
    }
    file << root.Dump(2) << '\n';
    if (!file)
    {
        error = "Failed while writing game project file: " + path.string();
        return false;
    }
    return true;
}

std::filesystem::path GameProject::FindProjectFile(
    const std::filesystem::path& startDir, const std::filesystem::path& exeDir)
{
    std::filesystem::path root = startDir.empty()
        ? std::filesystem::current_path() : startDir;
    for (int i = 0; i < 6 && !root.empty(); ++i)
    {
        if (auto found = FindInDirectory(root); !found.empty())
        {
            return found;
        }
        const std::filesystem::path parent = root.parent_path();
        if (parent == root)
        {
            break;
        }
        root = parent;
    }
    if (!exeDir.empty())
    {
        std::filesystem::path exeRoot = exeDir;
        for (int i = 0; i < 4 && !exeRoot.empty(); ++i)
        {
            if (auto found = FindInDirectory(exeRoot); !found.empty())
            {
                return found;
            }
            const std::filesystem::path parent = exeRoot.parent_path();
            if (parent == exeRoot)
            {
                break;
            }
            exeRoot = parent;
        }
    }
    return {};
}

} // namespace Aether::Game
