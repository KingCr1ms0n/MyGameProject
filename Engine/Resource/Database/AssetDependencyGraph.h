#pragma once

#include <cstddef>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "Resource/Asset/AssetId.h"

namespace Aether::Resource
{

// Directed dependency graph: an edge (from -> to) means "from depends on to".
// Used for cascade invalidation of derived imports and for cycle detection.
class AssetDependencyGraph
{
public:
    bool AddEdge(AssetId from, AssetId to);
    bool RemoveEdge(AssetId from, AssetId to);
    bool RemoveNode(AssetId id);
    void Clear() noexcept;

    bool HasEdge(AssetId from, AssetId to) const;
    bool WouldCreateCycle(AssetId from, AssetId to) const;
    bool HasCycle() const;

    std::vector<AssetId> GetDependencies(AssetId id) const;
    std::vector<AssetId> GetTransitiveDependencies(AssetId id) const;
    std::vector<AssetId> GetDependents(AssetId id) const;

    // Returns id plus every asset that transitively depends on it.
    std::vector<AssetId> GetInvalidatedBy(AssetId id) const;

    std::size_t GetNodeCount() const;
    std::size_t GetEdgeCount() const;

private:
    struct Edges
    {
        std::unordered_set<AssetId> Dependencies;
        std::unordered_set<AssetId> Dependents;
    };

    mutable std::mutex m_mutex;
    std::unordered_map<AssetId, Edges> m_nodes;
    std::size_t m_edgeCount = 0;
};

} // namespace Aether::Resource
