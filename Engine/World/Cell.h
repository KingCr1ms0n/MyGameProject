#pragma once

#include <cstdint>
#include <vector>

#include "Scene/EntityId.h"
#include "World/WorldSpace.h"

namespace Aether::World
{

enum class CellState : uint8_t
{
    Unloaded = 0,
    Loading,
    Active,
    Unloading
};

// Data layers attached to a cell. Environment systems subscribe to the layers
// they own so activation/deactivation can dispatch per-layer work.
namespace CellLayer
{
    constexpr uint32_t Terrain = 1u << 0;
    constexpr uint32_t Vegetation = 1u << 1;
    constexpr uint32_t Water = 1u << 2;
    constexpr uint32_t Roads = 1u << 3;
    constexpr uint32_t Gameplay = 1u << 4;
    constexpr uint32_t All = Terrain | Vegetation | Water | Roads | Gameplay;
}

// Contract header (frozen before Wave B parallel tasks).
struct Cell
{
    CellId Id = CellId::Invalid();
    CellCoord Coord{};
    CellState State = CellState::Unloaded;
    uint32_t Layers = CellLayer::All;
    float Distance = 0.0f;
    uint32_t HlodLevel = 0;
    Scene::EntityId RootEntity = Scene::EntityId::Invalid();
    std::vector<Scene::EntityId> Entities;

    bool AddEntity(Scene::EntityId id);
    bool RemoveEntity(Scene::EntityId id);
    bool HasEntity(Scene::EntityId id) const noexcept;
    std::size_t GetEntityCount() const noexcept { return Entities.size(); }
};

} // namespace Aether::World
