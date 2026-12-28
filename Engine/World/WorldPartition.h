#pragma once

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include "Core/Math/Vector3.h"
#include "Scene/EntityId.h"
#include "Scene/World.h"
#include "World/Cell.h"
#include "World/CellEvent.h"
#include "World/HLOD.h"
#include "World/WorldSpace.h"

namespace Aether::World
{

// Owns cell activation/deactivation, data layers, HLOD selection and the
// mapping between Scene::World entities and cells. Cell activation publishes
// CellEvent through CellLifecycle so OW-009's ResourceStreamer can register
// real cell assets on the game thread.
class WorldPartition
{
public:
    explicit WorldPartition(WorldSpace space = {});
    ~WorldPartition() = default;

    void SetHLODSelector(std::unique_ptr<IHLODSelector> selector);
    void EnableSceneIntegration(Scene::World& world, bool manageEntities = true);
    void DisableSceneIntegration() noexcept;

    WorldSpace& GetSpace() noexcept { return m_space; }
    const WorldSpace& GetSpace() const noexcept { return m_space; }
    CellLifecycle& GetLifecycle() noexcept { return m_lifecycle; }
    const CellLifecycle& GetLifecycle() const noexcept { return m_lifecycle; }
    Scene::World* GetSceneWorld() noexcept { return m_sceneWorld; }

    Cell& GetOrCreateCell(CellId id);
    Cell* FindCell(CellId id) noexcept;
    const Cell* FindCell(CellId id) const noexcept;
    std::size_t GetCellCount() const noexcept { return m_cells.size(); }
    std::size_t GetActiveCellCount() const noexcept;
    const std::unordered_map<CellId, Cell>& GetCells() const noexcept { return m_cells; }

    // Updates active cells around cameraPos (local origin-shifted coordinates).
    // Returns the sorted list of active CellIds and dispatches lifecycle events.
    std::vector<CellId> Update(const Math::Vector3& cameraPos,
        float loadRadius, float unloadRadius, uint32_t layers = CellLayer::All);

    bool ActivateCell(CellId id, uint32_t layers = CellLayer::All);
    bool DeactivateCell(CellId id);
    bool SetCellLayers(CellId id, uint32_t layers);
    void DeactivateAll();

    bool AssignEntityToCell(Scene::EntityId entity, CellId cell);
    bool UnassignEntity(Scene::EntityId entity);
    bool MoveEntityToCell(Scene::EntityId entity, CellId targetCell);
    CellId GetCellOfEntity(Scene::EntityId entity) const noexcept;

private:
    void CreateCellRootEntity(Cell& cell);
    void DestroyCellEntities(Cell& cell);
    void Publish(CellEventType type, const Cell& cell,
        Scene::EntityId entity = Scene::EntityId::Invalid(),
        CellId fromCell = CellId::Invalid());

    WorldSpace m_space;
    std::unique_ptr<IHLODSelector> m_hlodSelector =
        std::make_unique<DistanceHLODSelector>();
    CellLifecycle m_lifecycle;
    std::unordered_map<CellId, Cell> m_cells;
    std::unordered_map<Scene::EntityId, CellId> m_entityCells;
    Scene::World* m_sceneWorld = nullptr;
    bool m_manageEntities = true;
};

} // namespace Aether::World
