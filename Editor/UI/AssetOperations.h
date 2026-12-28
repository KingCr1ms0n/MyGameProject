#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Editor/UI/EditorCommandStack.h"
#include "Resource/Asset/AssetId.h"
#include "Scene/EntityId.h"
#include "Scene/World.h"

namespace Aether::Editor
{

constexpr std::string_view kAssetDragPayloadType = "AETHER_ASSET";

// Resolves a relative content path, rejecting absolute paths and ".." escape.
std::optional<std::filesystem::path> ResolveAssetPath(
    const std::filesystem::path& contentRoot, std::string_view relativePath);

bool RenameAsset(const std::filesystem::path& source, std::string_view newName,
    std::filesystem::path& outNewPath);
bool DeleteAsset(const std::filesystem::path& path);

std::string MakeAssetDragPayload(std::string_view relativePath);
bool ParseAssetDragPayload(std::string_view payload, std::string& outRelativePath);

struct PrefabEntity
{
    std::string Name;
    EntityTransformSnapshot Transform;
    Resource::AssetId MeshAsset;
    Resource::AssetId MaterialAsset;
    bool Visible = true;
};

struct PrefabData
{
    std::string Name;
    int32_t Version = 1;
    std::vector<PrefabEntity> Entities;
};

bool CaptureEntityAsPrefab(const Scene::World& world, Scene::EntityId id,
    std::string name, PrefabData& outPrefab);
bool InstantiatePrefab(const PrefabData& prefab, Scene::World& world,
    std::vector<Scene::EntityId>* outIds = nullptr);
bool SavePrefab(const PrefabData& prefab, const std::filesystem::path& path);
bool LoadPrefab(const std::filesystem::path& path, PrefabData& outPrefab);

} // namespace Aether::Editor
