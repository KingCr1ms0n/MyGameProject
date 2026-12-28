#include "World/WorldPartition.h"

#include <algorithm>
#include <utility>

#include "Scene/Component/TransformComponent.h"

namespace Aether::World
{

namespace
{

// Matches WorldSpace::CellsInRadius's cell-bounds tolerance so activation and
// unload never disagree about the same cell at the same radius.
bool IsCellWithinRadius(const Math::Vector3& center,
    const Math::Vector3& cameraPos, float radius, float cellSize) noexcept
{
    const float dx = center.X - cameraPos.X;
    const float dz = center.Z - cameraPos.Z;
    return dx * dx + dz * dz <= radius * radius + cellSize * cellSize * 0.5f;
}

} // namespace

WorldPartition::WorldPartition(WorldSpace space)
    : m_space(std::move(space))
{
}

void WorldPartition::SetHLODSelector(std::unique_ptr<IHLODSelector> selector)
{
    if (selector)
    {
        m_hlodSelector = std::move(selector);
    }
}

void WorldPartition::EnableSceneIntegration(Scene::World& world, bool manageEntities)
{
    m_sceneWorld = &world;
    m_manageEntities = manageEntities;
}

void WorldPartition::DisableSceneIntegration() noexcept
{
    m_sceneWorld = nullptr;
}

Cell& WorldPartition::GetOrCreateCell(CellId id)
{
    auto [it, inserted] = m_cells.try_emplace(id);
    if (inserted)
    {
        it->second.Id = id;
        it->second.Coord = m_space.FromCellId(id);
        it->second.State = CellState::Unloaded;
    }
    return it->second;
}

Cell* WorldPartition::FindCell(CellId id) noexcept
{
    const auto it = m_cells.find(id);
    return it == m_cells.end() ? nullptr : &it->second;
}

const Cell* WorldPartition::FindCell(CellId id) const noexcept
{
    const auto it = m_cells.find(id);
    return it == m_cells.end() ? nullptr : &it->second;
}

std::size_t WorldPartition::GetActiveCellCount() const noexcept
{
    std::size_t count = 0;
    for (const auto& [id, cell] : m_cells)
    {
        (void)id;
        if (cell.State == CellState::Active) ++count;
    }
    return count;
}

std::vector<CellId> WorldPartition::Update(const Math::Vector3& cameraPos,
    float loadRadius, float unloadRadius, uint32_t layers)
{
    // Hysteresis requires unloadRadius >= loadRadius; otherwise a cell activated
    // by the load pass would be immediately deactivated by the unload pass.
    const float effectiveUnloadRadius = std::max(loadRadius, unloadRadius);
    const float cellSize = m_space.GetCellSize();
    const std::vector<CellCoord> coords = m_space.CellsInRadius(cameraPos, loadRadius);

    for (CellCoord coord : coords)
    {
        const CellId id = m_space.ToCellId(coord);
        Cell& cell = GetOrCreateCell(id);
        const Math::Vector3 center = m_space.CellCenter(coord);
        const float dx = center.X - cameraPos.X;
        const float dz = center.Z - cameraPos.Z;
        cell.Distance = std::sqrt(dx * dx + dz * dz);
        cell.HlodLevel = m_hlodSelector
            ? m_hlodSelector->SelectLevel(cell.Distance, 0.0f) : 0;
        if (cell.State != CellState::Active)
        {
            ActivateCell(id, layers);
        }
        else if (cell.Layers != layers)
        {
            SetCellLayers(id, layers);
        }
    }

    for (auto& [id, cell] : m_cells)
    {
        const Math::Vector3 center = m_space.CellCenter(cell.Coord);
        const float dx = center.X - cameraPos.X;
        const float dz = center.Z - cameraPos.Z;
        cell.Distance = std::sqrt(dx * dx + dz * dz);
        cell.HlodLevel = m_hlodSelector
            ? m_hlodSelector->SelectLevel(cell.Distance, 0.0f) : 0;
        if (cell.State == CellState::Active &&
            !IsCellWithinRadius(center, cameraPos, effectiveUnloadRadius, cellSize))
        {
            DeactivateCell(id);
        }
    }

    std::vector<CellId> active;
    active.reserve(m_cells.size());
    for (const auto& [id, cell] : m_cells)
    {
        if (cell.State == CellState::Active)
        {
            active.push_back(id);
        }
    }
    std::sort(active.begin(), active.end());
    m_lifecycle.Dispatch();
    return active;
}

bool WorldPartition::ActivateCell(CellId id, uint32_t layers)
{
    if (!id.IsValid())
    {
        return false;
    }
    Cell& cell = GetOrCreateCell(id);
    if (cell.State == CellState::Active)
    {
        return false;
    }
    cell.State = CellState::Active;
    cell.Layers = layers;
    if (m_sceneWorld && !cell.RootEntity.IsValid())
    {
        CreateCellRootEntity(cell);
    }
    Publish(CellEventType::Activated, cell);
    return true;
}

bool WorldPartition::DeactivateCell(CellId id)
{
    Cell* cell = FindCell(id);
    if (!cell || cell->State != CellState::Active)
    {
        return false;
    }
    Publish(CellEventType::Deactivated, *cell);
    if (m_manageEntities && m_sceneWorld)
    {
        DestroyCellEntities(*cell);
    }
    cell->State = CellState::Unloaded;
    for (auto it = m_entityCells.begin(); it != m_entityCells.end(); )
    {
        if (it->second == id)
        {
            it = m_entityCells.erase(it);
        }
        else
        {
            ++it;
        }
    }
    return true;
}

bool WorldPartition::SetCellLayers(CellId id, uint32_t layers)
{
    Cell* cell = FindCell(id);
    if (!cell || cell->Layers == layers)
    {
        return false;
    }
    cell->Layers = layers;
    Publish(CellEventType::LayerChanged, *cell);
    return true;
}

void WorldPartition::DeactivateAll()
{
    std::vector<CellId> ids;
    ids.reserve(m_cells.size());
    for (const auto& [id, cell] : m_cells)
    {
        (void)cell;
        ids.push_back(id);
    }
    for (CellId id : ids)
    {
        DeactivateCell(id);
    }
    m_lifecycle.Dispatch();
}

bool WorldPartition::AssignEntityToCell(Scene::EntityId entity, CellId cellId)
{
    if (!entity.IsValid() || !cellId.IsValid() ||
        (m_sceneWorld && !m_sceneWorld->IsAlive(entity)))
    {
        return false;
    }
    const CellId previous = GetCellOfEntity(entity);
    if (previous == cellId)
    {
        return false;
    }
    if (previous.IsValid())
    {
        return MoveEntityToCell(entity, cellId);
    }
    Cell& cell = GetOrCreateCell(cellId);
    if (m_sceneWorld && !cell.RootEntity.IsValid())
    {
        CreateCellRootEntity(cell);
    }
    cell.AddEntity(entity);
    m_entityCells[entity] = cellId;
    if (m_sceneWorld && cell.RootEntity.IsValid())
    {
        m_sceneWorld->SetParent(entity, cell.RootEntity);
    }
    Publish(CellEventType::EntityMoved, cell, entity, CellId::Invalid());
    return true;
}

bool WorldPartition::UnassignEntity(Scene::EntityId entity)
{
    const CellId cellId = GetCellOfEntity(entity);
    if (!cellId.IsValid())
    {
        return false;
    }
    Cell* cell = FindCell(cellId);
    if (cell)
    {
        cell->RemoveEntity(entity);
        if (m_sceneWorld && cell->RootEntity.IsValid())
        {
            m_sceneWorld->SetParent(entity, Scene::EntityId::Invalid());
        }
        Publish(CellEventType::EntityMoved, *cell, entity, cellId);
    }
    m_entityCells.erase(entity);
    return true;
}

bool WorldPartition::MoveEntityToCell(Scene::EntityId entity, CellId targetCell)
{
    const CellId from = GetCellOfEntity(entity);
    if (!from.IsValid() || !targetCell.IsValid() || from == targetCell)
    {
        return false;
    }
    if (Cell* source = FindCell(from))
    {
        source->RemoveEntity(entity);
    }
    Cell& target = GetOrCreateCell(targetCell);
    if (m_sceneWorld && !target.RootEntity.IsValid())
    {
        CreateCellRootEntity(target);
    }
    target.AddEntity(entity);
    m_entityCells[entity] = targetCell;
    if (m_sceneWorld && target.RootEntity.IsValid())
    {
        m_sceneWorld->SetParent(entity, target.RootEntity);
    }
    Publish(CellEventType::EntityMoved, target, entity, from);
    return true;
}

CellId WorldPartition::GetCellOfEntity(Scene::EntityId entity) const noexcept
{
    const auto it = m_entityCells.find(entity);
    return it == m_entityCells.end() ? CellId::Invalid() : it->second;
}

void WorldPartition::CreateCellRootEntity(Cell& cell)
{
    if (!m_sceneWorld)
    {
        return;
    }
    const Scene::Entity root = m_sceneWorld->CreateEntity(
        "Cell_" + std::to_string(cell.Coord.X) + "_" + std::to_string(cell.Coord.Z));
    auto& transform = m_sceneWorld->AddComponent<Scene::TransformComponent>(root.GetId());
    transform.Position = m_space.CellCenter(cell.Coord);
    transform.RefreshLocal();
    cell.RootEntity = root.GetId();
}

void WorldPartition::DestroyCellEntities(Cell& cell)
{
    if (!m_sceneWorld)
    {
        cell.Entities.clear();
        cell.RootEntity = Scene::EntityId::Invalid();
        return;
    }
    for (Scene::EntityId entityId : cell.Entities)
    {
        m_sceneWorld->DestroyEntity(entityId);
    }
    cell.Entities.clear();
    if (cell.RootEntity.IsValid())
    {
        m_sceneWorld->DestroyEntity(cell.RootEntity);
        cell.RootEntity = Scene::EntityId::Invalid();
    }
}

void WorldPartition::Publish(CellEventType type, const Cell& cell,
    Scene::EntityId entity, CellId fromCell)
{
    CellEvent event;
    event.Type = type;
    event.Id = cell.Id;
    event.Coord = cell.Coord;
    event.Layers = cell.Layers;
    event.Entity = entity;
    event.FromCell = fromCell;
    m_lifecycle.Publish(event);
}

} // namespace Aether::World
