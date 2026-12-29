#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "Core/Math/Vector3.h"
#include "World/WorldSpace.h"

namespace Aether::Gameplay
{

struct CellCoordHash
{
    size_t operator()(World::CellCoord c) const noexcept
    {
        const uint64_t x = static_cast<uint32_t>(c.X);
        const uint64_t z = static_cast<uint32_t>(c.Z);
        return static_cast<size_t>((x << 32) | z);
    }
};

// OW-018 scheduling: World Partition cell activation/sleep, round-robin
// path-query budget and simple group membership (leader = lowest NPC id).
class NpcScheduler
{
public:
    void Configure(float cellSize, uint32_t maxPathQueriesPerFrame,
        uint32_t maxActiveAgents) noexcept;

    World::CellCoord CellFor(const Math::Vector3& position) const noexcept;
    void SetCellActive(World::CellCoord cell, bool active);
    bool IsCellActive(World::CellCoord cell) const noexcept;
    void SetDefaultCellsActive(bool active) noexcept { m_defaultCellActive = active; }

    void Register(uint32_t npcId, const Math::Vector3& position, uint32_t groupId = 0);
    void Unregister(uint32_t npcId) noexcept;
    void UpdatePosition(uint32_t npcId, const Math::Vector3& position);
    void SetNeedsPath(uint32_t npcId) noexcept;
    bool IsRegistered(uint32_t npcId) const noexcept;
    bool IsActive(uint32_t npcId) const noexcept;
    uint32_t GetGroupId(uint32_t npcId) const noexcept;

    // Round-robin within the per-frame path query budget.
    std::vector<uint32_t> SelectPathQueries(double now);
    std::vector<uint32_t> SelectActiveIds() const;
    uint32_t GetGroupLeader(uint32_t groupId) const noexcept;
    std::vector<uint32_t> GetGroupMembers(uint32_t groupId) const;
    std::vector<World::CellCoord> GetActiveCells() const;

    std::size_t GetRegisteredCount() const noexcept { return m_entries.size(); }
    std::size_t GetActiveCount() const noexcept;
    std::size_t GetCellCount() const noexcept { return m_cellActive.size(); }
    void Clear() noexcept;

private:
    struct Entry
    {
        uint32_t Id = 0;
        uint32_t GroupId = 0;
        World::CellCoord Cell{};
        bool NeedsPath = false;
        double LastPathRequest = -1e9;
    };

    float m_cellSize = 64.0f;
    uint32_t m_maxPathQueriesPerFrame = 4;
    uint32_t m_maxActiveAgents = 64;
    bool m_defaultCellActive = true;
    std::size_t m_cursor = 0;
    std::unordered_map<uint32_t, Entry> m_entries;
    std::vector<uint32_t> m_order;
    std::unordered_map<World::CellCoord, bool, CellCoordHash> m_cellActive;
};

} // namespace Aether::Gameplay
