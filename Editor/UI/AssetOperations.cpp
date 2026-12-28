#include "Editor/UI/AssetOperations.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <sstream>

#include "Core/Config/Config.h"
#include "Core/FileSystem/FileSystem.h"
#include "Editor/UI/EditorState.h"
#include "Resource/Asset/AssetId.h"
#include "Scene/Component/MeshRendererComponent.h"
#include "Scene/Component/TransformComponent.h"

namespace Aether::Editor
{

namespace
{

bool IsSafeName(std::string_view name)
{
    if (name.empty() || name == "." || name == "..")
    {
        return false;
    }
    return name.find_first_of("/\\:*?\"<>|") == std::string_view::npos;
}

Resource::AssetId ParseAssetIdText(std::string_view text)
{
    const std::size_t colon = text.find(':');
    if (colon == std::string_view::npos)
    {
        return Resource::AssetId::Invalid();
    }
    const Resource::AssetType type = Resource::AssetTypeFromString(text.substr(0, colon));
    if (type == Resource::AssetType::Unknown)
    {
        return Resource::AssetId::Invalid();
    }
    uint64_t hash = 0;
    const auto hex = text.substr(colon + 1);
    const auto [ptr, ec] = std::from_chars(hex.data(), hex.data() + hex.size(), hash, 16);
    if (ec != std::errc{} || ptr != hex.data() + hex.size())
    {
        return Resource::AssetId::Invalid();
    }
    return Resource::AssetId{hash, type};
}

float ParseFloat(std::string_view text, float fallback = 0.0f)
{
    float value = fallback;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    return ec == std::errc{} && ptr == text.data() + text.size() ? value : fallback;
}

std::string FloatText(float value)
{
    std::ostringstream stream;
    stream << value;
    return stream.str();
}

void SetTransform(Scene::World& world, Scene::EntityId id,
    const EntityTransformSnapshot& snapshot)
{
    if (auto* transform = world.GetComponent<Scene::TransformComponent>(id))
    {
        transform->UseCustomLocalMatrix = false;
        transform->Position = snapshot.Position;
        transform->Rotation = snapshot.Rotation;
        transform->Scale = snapshot.Scale;
        transform->RefreshLocal();
        transform->MarkDirty();
    }
}

} // namespace

std::optional<std::filesystem::path> ResolveAssetPath(
    const std::filesystem::path& contentRoot, std::string_view relativePath)
{
    if (relativePath.empty())
    {
        return std::nullopt;
    }
    std::filesystem::path relative(relativePath);
    if (relative.is_absolute())
    {
        return std::nullopt;
    }
    for (const auto& part : relative)
    {
        if (part == "..")
        {
            return std::nullopt;
        }
    }
    std::error_code ec;
    const std::filesystem::path resolved = (contentRoot / relative).lexically_normal();
    const std::filesystem::path root = contentRoot.lexically_normal();
    const std::string rootStr = root.generic_string();
    const std::string resolvedStr = resolved.generic_string();
    if (resolvedStr.rfind(rootStr, 0) != 0 ||
        (resolvedStr.size() > rootStr.size() && resolvedStr[rootStr.size()] != '/'))
    {
        return std::nullopt;
    }
    return resolved;
}

bool RenameAsset(const std::filesystem::path& source, std::string_view newName,
    std::filesystem::path& outNewPath)
{
    if (!IsSafeName(newName) || !Aether::FileSystem::IsRegularFile(source))
    {
        return false;
    }
    std::string targetName(newName);
    const std::string sourceExt = source.extension().string();
    if (std::filesystem::path(targetName).extension().empty() && !sourceExt.empty())
    {
        targetName += sourceExt;
    }
    const std::filesystem::path target = source.parent_path() / targetName;
    if (std::filesystem::exists(target))
    {
        return false;
    }
    std::error_code ec;
    std::filesystem::rename(source, target, ec);
    if (ec)
    {
        return false;
    }
    outNewPath = target;
    return true;
}

bool DeleteAsset(const std::filesystem::path& path)
{
    if (!Aether::FileSystem::IsRegularFile(path))
    {
        return false;
    }
    std::error_code ec;
    return std::filesystem::remove(path, ec) && !ec;
}

std::string MakeAssetDragPayload(std::string_view relativePath)
{
    std::string canonical(relativePath);
    std::replace(canonical.begin(), canonical.end(), '\\', '/');
    return std::string(kAssetDragPayloadType) + ":" + canonical;
}

bool ParseAssetDragPayload(std::string_view payload, std::string& outRelativePath)
{
    const std::string prefix = std::string(kAssetDragPayloadType) + ":";
    if (payload.rfind(prefix, 0) != 0)
    {
        return false;
    }
    const std::string path(payload.substr(prefix.size()));
    if (path.empty() || std::filesystem::path(path).is_absolute())
    {
        return false;
    }
    for (const auto& part : std::filesystem::path(path))
    {
        if (part == "..")
        {
            return false;
        }
    }
    outRelativePath = path;
    return true;
}

bool CaptureEntityAsPrefab(const Scene::World& world, Scene::EntityId id,
    std::string name, PrefabData& outPrefab)
{
    if (!world.IsAlive(id))
    {
        return false;
    }
    PrefabData prefab;
    prefab.Name = name.empty() ? world.GetEntityName(id) : std::move(name);
    PrefabEntity entity;
    entity.Name = world.GetEntityName(id);
    if (const auto* transform = world.GetComponent<Scene::TransformComponent>(id))
    {
        entity.Transform = { transform->Position, transform->Rotation, transform->Scale };
    }
    if (const auto* mesh = world.GetComponent<Scene::MeshRendererComponent>(id))
    {
        entity.MeshAsset = mesh->MeshAsset;
        entity.MaterialAsset = mesh->MaterialAsset;
        entity.Visible = mesh->Visible;
    }
    prefab.Entities.push_back(std::move(entity));
    outPrefab = std::move(prefab);
    return true;
}

bool InstantiatePrefab(const PrefabData& prefab, Scene::World& world,
    std::vector<Scene::EntityId>* outIds)
{
    std::vector<Scene::EntityId> created;
    for (const auto& entity : prefab.Entities)
    {
        const Scene::Entity spawned = EditorState::CreateEntity(
            world, entity.Name, entity.MeshAsset);
        SetTransform(world, spawned.GetId(), entity.Transform);
        if (auto* mesh = world.GetComponent<Scene::MeshRendererComponent>(spawned.GetId()))
        {
            mesh->MaterialAsset = entity.MaterialAsset;
            mesh->Visible = entity.Visible;
        }
        created.push_back(spawned.GetId());
    }
    const bool ok = !created.empty();
    if (outIds)
    {
        *outIds = std::move(created);
    }
    return ok;
}

bool SavePrefab(const PrefabData& prefab, const std::filesystem::path& path)
{
    Config::Config config;
    config.Set("Prefab.name", prefab.Name);
    config.Set("Prefab.version", std::to_string(prefab.Version));
    config.Set("Prefab.entityCount", std::to_string(prefab.Entities.size()));
    for (std::size_t i = 0; i < prefab.Entities.size(); ++i)
    {
        const auto& entity = prefab.Entities[i];
        const std::string section = "Entity" + std::to_string(i) + ".";
        config.Set(section + "name", entity.Name);
        config.Set(section + "px", FloatText(entity.Transform.Position.X));
        config.Set(section + "py", FloatText(entity.Transform.Position.Y));
        config.Set(section + "pz", FloatText(entity.Transform.Position.Z));
        config.Set(section + "rx", FloatText(entity.Transform.Rotation.X));
        config.Set(section + "ry", FloatText(entity.Transform.Rotation.Y));
        config.Set(section + "rz", FloatText(entity.Transform.Rotation.Z));
        config.Set(section + "sx", FloatText(entity.Transform.Scale.X));
        config.Set(section + "sy", FloatText(entity.Transform.Scale.Y));
        config.Set(section + "sz", FloatText(entity.Transform.Scale.Z));
        config.Set(section + "mesh", entity.MeshAsset.ToString());
        config.Set(section + "material", entity.MaterialAsset.ToString());
        config.Set(section + "visible", entity.Visible ? "1" : "0");
    }
    return config.SaveToFile(path);
}

bool LoadPrefab(const std::filesystem::path& path, PrefabData& outPrefab)
{
    Config::Config config;
    if (!config.LoadFromFile(path))
    {
        return false;
    }
    PrefabData prefab;
    prefab.Name = config.GetString("Prefab.name");
    const int64_t version = config.GetInt("Prefab.version", 0);
    if (version != 1)
    {
        return false;
    }
    const int64_t count = config.GetInt("Prefab.entityCount", 0);
    if (count < 0 || count > 1024)
    {
        return false;
    }
    for (int64_t i = 0; i < count; ++i)
    {
        const std::string section = "Entity" + std::to_string(i) + ".";
        PrefabEntity entity;
        entity.Name = config.GetString(section + "name");
        entity.Transform.Position = {
            ParseFloat(config.GetString(section + "px")),
            ParseFloat(config.GetString(section + "py")),
            ParseFloat(config.GetString(section + "pz"))
        };
        entity.Transform.Rotation = {
            ParseFloat(config.GetString(section + "rx")),
            ParseFloat(config.GetString(section + "ry")),
            ParseFloat(config.GetString(section + "rz"))
        };
        entity.Transform.Scale = {
            ParseFloat(config.GetString(section + "sx"), 1.0f),
            ParseFloat(config.GetString(section + "sy"), 1.0f),
            ParseFloat(config.GetString(section + "sz"), 1.0f)
        };
        entity.MeshAsset = ParseAssetIdText(config.GetString(section + "mesh"));
        entity.MaterialAsset = ParseAssetIdText(config.GetString(section + "material"));
        entity.Visible = config.GetString(section + "visible", "1") != "0";
        prefab.Entities.push_back(std::move(entity));
    }
    outPrefab = std::move(prefab);
    return true;
}

} // namespace Aether::Editor
