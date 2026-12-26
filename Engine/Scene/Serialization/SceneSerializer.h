#pragma once

#include <filesystem>
#include <string>
#include <string_view>

#include "Resource/Asset/AssetManager.h"
#include "Scene/World.h"

namespace Aether::Scene::Serialization
{

// Human-readable JSON scene serialization. Stores entities, component values,
// parent-child hierarchy (as entity array indices) and stable AssetIds for all
// referenced resources. Saving and loading is byte-for-byte reversible for the
// serialized component set.
class SceneSerializer
{
public:
    static bool SaveToString(const World& world, const Resource::AssetManager* assets,
        std::string_view sceneName, std::string& output, std::string& error);
    static bool LoadFromString(World& world, Resource::AssetManager* assets,
        std::string_view text, std::string& error);

    static bool SaveToFile(const World& world, const Resource::AssetManager* assets,
        std::string_view sceneName, const std::filesystem::path& filePath, std::string& error);
    static bool LoadFromFile(World& world, Resource::AssetManager* assets,
        const std::filesystem::path& filePath, std::string& error);
};

} // namespace Aether::Scene::Serialization
