#include "Resource/Database/AssetDependencyGraph.h"

#include <algorithm>
#include <queue>
#include <utility>

namespace Aether::Resource
{

bool AssetDependencyGraph::AddEdge(AssetId from, AssetId to)
{
    if (!from.IsValid() || !to.IsValid() || from == to || WouldCreateCycle(from, to))
    {
        return false;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    auto& fromEdges = m_nodes[from];
    auto& toEdges = m_nodes[to];
    if (fromEdges.Dependencies.insert(to).second)
    {
        toEdges.Dependents.insert(from);
        ++m_edgeCount;
        return true;
    }
    return false;
}

bool AssetDependencyGraph::RemoveEdge(AssetId from, AssetId to)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto fromIt = m_nodes.find(from);
    if (fromIt == m_nodes.end() || fromIt->second.Dependencies.erase(to) == 0)
    {
        return false;
    }
    const auto toIt = m_nodes.find(to);
    if (toIt != m_nodes.end())
    {
        toIt->second.Dependents.erase(from);
    }
    --m_edgeCount;
    return true;
}

bool AssetDependencyGraph::RemoveNode(AssetId id)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_nodes.find(id);
    if (it == m_nodes.end())
    {
        return false;
    }
    for (AssetId dep : it->second.Dependencies)
    {
        auto depIt = m_nodes.find(dep);
        if (depIt != m_nodes.end())
        {
            depIt->second.Dependents.erase(id);
        }
        --m_edgeCount;
    }
    for (AssetId dependent : it->second.Dependents)
    {
        auto dependentIt = m_nodes.find(dependent);
        if (dependentIt != m_nodes.end())
        {
            dependentIt->second.Dependencies.erase(id);
        }
        --m_edgeCount;
    }
    m_nodes.erase(it);
    return true;
}

void AssetDependencyGraph::Clear() noexcept
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_nodes.clear();
    m_edgeCount = 0;
}

bool AssetDependencyGraph::HasEdge(AssetId from, AssetId to) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_nodes.find(from);
    return it != m_nodes.end() && it->second.Dependencies.count(to) > 0;
}

bool AssetDependencyGraph::WouldCreateCycle(AssetId from, AssetId to) const
{
    if (!from.IsValid() || !to.IsValid() || from == to)
    {
        return true;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    // Adding from -> to creates a cycle iff `from` is already reachable from `to`.
    std::unordered_set<AssetId> visited;
    std::vector<AssetId> stack{to};
    while (!stack.empty())
    {
        const AssetId current = stack.back();
        stack.pop_back();
        if (current == from)
        {
            return true;
        }
        if (!visited.insert(current).second)
        {
            continue;
        }
        const auto it = m_nodes.find(current);
        if (it != m_nodes.end())
        {
            for (AssetId dep : it->second.Dependencies)
            {
                stack.push_back(dep);
            }
        }
    }
    return false;
}

bool AssetDependencyGraph::HasCycle() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::unordered_map<AssetId, uint8_t> state; // 0 = unvisited, 1 = visiting, 2 = done
    for (const auto& [id, edges] : m_nodes)
    {
        (void)edges;
        if (state[id] != 0)
        {
            continue;
        }
        std::vector<std::pair<AssetId, bool>> stack{{id, false}};
        while (!stack.empty())
        {
            auto [node, finished] = stack.back();
            stack.pop_back();
            if (finished)
            {
                state[node] = 2;
                continue;
            }
            if (state[node] == 2)
            {
                continue;
            }
            if (state[node] == 1)
            {
                return true;
            }
            state[node] = 1;
            stack.push_back({node, true});
            const auto it = m_nodes.find(node);
            if (it != m_nodes.end())
            {
                for (AssetId dep : it->second.Dependencies)
                {
                    if (state[dep] == 1)
                    {
                        return true;
                    }
                    if (state[dep] == 0)
                    {
                        stack.push_back({dep, false});
                    }
                }
            }
        }
    }
    return false;
}

std::vector<AssetId> AssetDependencyGraph::GetDependencies(AssetId id) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<AssetId> result;
    const auto it = m_nodes.find(id);
    if (it != m_nodes.end())
    {
        result.assign(it->second.Dependencies.begin(), it->second.Dependencies.end());
        std::sort(result.begin(), result.end());
    }
    return result;
}

std::vector<AssetId> AssetDependencyGraph::GetTransitiveDependencies(AssetId id) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::unordered_set<AssetId> visited;
    std::vector<AssetId> stack;
    const auto root = m_nodes.find(id);
    if (root != m_nodes.end())
    {
        stack.assign(root->second.Dependencies.begin(), root->second.Dependencies.end());
    }
    while (!stack.empty())
    {
        const AssetId current = stack.back();
        stack.pop_back();
        if (!visited.insert(current).second)
        {
            continue;
        }
        const auto it = m_nodes.find(current);
        if (it != m_nodes.end())
        {
            for (AssetId dep : it->second.Dependencies)
            {
                if (visited.count(dep) == 0)
                {
                    stack.push_back(dep);
                }
            }
        }
    }
    std::vector<AssetId> result(visited.begin(), visited.end());
    std::sort(result.begin(), result.end());
    return result;
}

std::vector<AssetId> AssetDependencyGraph::GetDependents(AssetId id) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<AssetId> result;
    const auto it = m_nodes.find(id);
    if (it != m_nodes.end())
    {
        result.assign(it->second.Dependents.begin(), it->second.Dependents.end());
        std::sort(result.begin(), result.end());
    }
    return result;
}

std::vector<AssetId> AssetDependencyGraph::GetInvalidatedBy(AssetId id) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::unordered_set<AssetId> invalidated;
    if (m_nodes.count(id) > 0)
    {
        invalidated.insert(id);
    }
    std::queue<AssetId> queue;
    queue.push(id);
    while (!queue.empty())
    {
        const AssetId current = queue.front();
        queue.pop();
        const auto it = m_nodes.find(current);
        if (it == m_nodes.end())
        {
            continue;
        }
        for (AssetId dependent : it->second.Dependents)
        {
            if (invalidated.insert(dependent).second)
            {
                queue.push(dependent);
            }
        }
    }
    std::vector<AssetId> result(invalidated.begin(), invalidated.end());
    std::sort(result.begin(), result.end());
    return result;
}

std::size_t AssetDependencyGraph::GetNodeCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_nodes.size();
}

std::size_t AssetDependencyGraph::GetEdgeCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_edgeCount;
}

} // namespace Aether::Resource
