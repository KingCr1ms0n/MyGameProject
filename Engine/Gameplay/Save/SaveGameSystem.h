#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "Core/Math/Vector3.h"
#include "Scene/Component/CharacterStatsComponent.h"
#include "Scene/Component/GameTimeComponent.h"
#include "Scene/Component/InventoryComponent.h"
#include "Scene/EntityId.h"

namespace Aether::Scene
{
class World;
}

namespace Aether::Gameplay
{

// Demo001 contract section 2.5: JSON-persisted gameplay snapshot.
// GameTimeComponent is the authoritative clock; loading a save never reads
// Windows local time (GameplayContracts.md section 2.5).
struct InteractionState
{
    std::string EntityName;
    bool  Consumed = false;
    bool  DoorOpen = false;
    float CooldownSeconds = 0.0f;
};

struct SaveGameData
{
    float Version = 1.0f;
    Scene::GameTimeComponent Time;
    Scene::CharacterStatsComponent Stats;
    Scene::InventoryComponent Inventory;
    Math::Vector3 PlayerFeetPosition;
    bool HasPlayer = false;
    // M8-03: persisted door / harvest / pickup interaction state.
    std::vector<InteractionState> Interactions;
};

class SaveGameSystem
{
public:
    explicit SaveGameSystem(std::filesystem::path saveDirectory);

    bool Save(const std::string& slotName, const SaveGameData& data);
    bool Load(const std::string& slotName, SaveGameData& out) const;
    bool Exists(const std::string& slotName) const;
    // M8-04: removes a save slot when starting a brand-new game.
    bool Delete(const std::string& slotName) const;

    // Restores Time (with InitializedFromSave = true), Stats, Inventory and
    // PlayerFeetPosition into the live ECS world.
    static void ApplyToWorld(Scene::World& world, Scene::EntityId player,
                             const SaveGameData& data);
    static SaveGameData CaptureFromWorld(const Scene::World& world,
                                         Scene::EntityId player);

private:
    std::filesystem::path SlotPath(const std::string& slotName) const;

    std::filesystem::path m_saveDirectory;
};

} // namespace Aether::Gameplay
