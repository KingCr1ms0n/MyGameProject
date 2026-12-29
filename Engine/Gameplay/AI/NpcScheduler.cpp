#include "Gameplay/AI/NpcScheduler.h"

#include <algorithm>
#include <cmath>

namespace Aether::Gameplay
{

namespace
{

int32_t FloorToCell(float value, float cellSize) noexcept
{
    return static_cast<int32_t>(std::floor(value / cellSize));
}

} // namespace

void NpcScheduler::Configure(float cellSize, uint32_t maxPathQueriesPerFrame,
    uint32_t maxActiveAgents) noexcept
{
    m_cellSize = std::max(1.0f, cellSize);
    m_maxPathQueriesPerFrame = std::max(1u, maxPathQueriesPerFrame);
    m_maxActiveAgents = std::max(1u, maxActiveAgents);
}

World::CellCoord NpcScheduler::CellFor(const Math::Vector3& position) const noexcept
{
    return { FloorToCell(position.X, m_cellSize), FloorToCell(position.Z, m_cellSize) };
}

void NpcScheduler::SetCellActive(World::CellCoord cell, bool active)
{
    if (active && m_cellActive.size() > 4096) return;
    m_cellActive[cell] = active;
    for (auto& [id, entry] : m_entries)
    {
        if (entry.Cell == cell) entry.NeedsPath = true;
    }
}

bool NpcScheduler::IsCellActive(World::CellCoord cell) const noexcept
{
    const auto it = m_cellActive.find(cell);
    return it != m_cellActive.end() ? it->second : m_defaultCellActive;
}

void NpcScheduler::Register(uint32_t npcId, const Math::Vector3& position, uint32_t groupId)
{
    if (npcId == 0) return;
    Entry entry;
    entry.Id = npcId;
    entry.GroupId = groupId;
    entry.Cell = CellFor(position);
    const auto [it, inserted] = m_entries.emplace(npcId, entry);
    if (inserted)
    {
        m_order.push_back(npcId);
    }
    else
    {
        it->second.GroupId = groupId;
        it->second.Cell = entry.Cell;
    }
}

void NpcScheduler::Unregister(uint32_t npcId) noexcept
{
    if (m_entries.erase(npcId) == 0) return;
    m_order.erase(std::remove(m_order.begin(), m_order.end(), npcId), m_order.end());
    m_cursor = m_order.empty() ? 0 : m_cursor % m_order.size();
}

void NpcScheduler::UpdatePosition(uint32_t npcId, const Math::Vector3& position)
{
    auto it = m_entries.find(npcId);
    if (it == m_entries.end()) return;
    const World::CellCoord cell = CellFor(position);
    if (cell == it->second.Cell) return;
    it->second.Cell = cell;
    it->second.NeedsPath = true;
}

void NpcScheduler::SetNeedsPath(uint32_t npcId) noexcept
{
    if (auto it = m_entries.find(npcId); it != m_entries.end())
    {
        it->second.NeedsPath = true;
    }
}

bool NpcScheduler::IsRegistered(uint32_t npcId) const noexcept
{
    return m_entries.find(npcId) != m_entries.end();
}

bool NpcScheduler::IsActive(uint32_t npcId) const noexcept
{
    const auto it = m_entries.find(npcId);
    return it != m_entries.end() && IsCellActive(it->second.Cell);
}

uint32_t NpcScheduler::GetGroupId(uint32_t npcId) const noexcept
{
    const auto it = m_entries.find(npcId);
    return it != m_entries.end() ? it->second.GroupId : 0;
}

std::vector<uint32_t> NpcScheduler::SelectPathQueries(double now)
{
    std::vector<uint32_t> selected;
    if (m_order.empty()) return selected;
    const std::size_t count = m_order.size();
    const std::size_t start = m_cursor % count;
    for (std::size_t offset = 0; offset < count && selected.size() < m_maxPathQueriesPerFrame; ++offset)
    {
        const uint32_t id = m_order[(start + offset) % count];
        auto it = m_entries.find(id);
        if (it == m_entries.end() || !it->second.NeedsPath || !IsCellActive(it->second.Cell))
        {
            continue;
        }
        if (now - it->second.LastPathRequest < 0.1) continue;
        it->second.NeedsPath = false;
        it->second.LastPathRequest = now;
        selected.push_back(id);
        m_cursor = (start + offset + 1) % count;
    }
    return selected;
}

std::vector<uint32_t> NpcScheduler::SelectActiveIds() const
{
    std::vector<uint32_t> ids;
    for (uint32_t id : m_order)
    {
        if (ids.size() >= m_maxActiveAgents) break;
        if (IsActive(id)) ids.push_back(id);
    }
    return ids;
}

std::size_t NpcScheduler::GetActiveCount() const noexcept
{
    std::size_t count = 0;
    for (uint32_t id : m_order)
    {
        if (count >= m_maxActiveAgents) break;
        if (IsActive(id)) ++count;
    }
    return count;
}

uint32_t NpcScheduler::GetGroupLeader(uint32_t groupId) const noexcept
{
    if (groupId == 0) return 0;
    uint32_t leader = 0;
    for (const auto& [id, entry] : m_entries)
    {
        if (entry.GroupId != groupId) continue;
        if (leader == 0 || id < leader) leader = id;
    }
    return leader;
}

std::vector<uint32_t> NpcScheduler::GetGroupMembers(uint32_t groupId) const
{
    std::vector<uint32_t> members;
    if (groupId == 0) return members;
    for (const auto& [id, entry] : m_entries)
    {
        if (entry.GroupId == groupId) members.push_back(id);
    }
    std::sort(members.begin(), members.end());
    return members;
}

std::vector<World::CellCoord> NpcScheduler::GetActiveCells() const
{
    std::vector<World::CellCoord> cells;
    for (const auto& [cell, active] : m_cellActive)
    {
        if (active) cells.push_back(cell);
    }
    return cells;
}

void NpcScheduler::Clear() noexcept
{
    m_entries.clear();
    m_order.clear();
    m_cellActive.clear();
    m_cursor = 0;
}

} // namespace Aether::Gameplay
