#include "World/Terrain/Chunk/TerrainChunkStreamer.h"

#include <algorithm>
#include <unordered_set>

#include "World/Terrain/ITerrainQuery.h"

namespace Aether::World
{

TerrainChunkStreamer::TerrainChunkStreamer(TerrainChunkConfig config)
    : m_config(std::move(config))
{
}

TerrainChunkStreamStats TerrainChunkStreamer::Update(
    const std::vector<TerrainChunkKey>& desired,
    const ITerrainQuery& terrain,
    uint32_t maxLoadsPerFrame)
{
    TerrainChunkStreamStats stats;
    const std::unordered_set<TerrainChunkKey> desiredSet(
        desired.begin(), desired.end());

    // Unload chunks no longer desired so GPU/CPU memory stays bounded.
    for (auto it = m_states.begin(); it != m_states.end(); )
    {
        if (desiredSet.find(it->first) == desiredSet.end())
        {
            m_chunks.erase(it->first);
            it = m_states.erase(it);
            ++stats.UnloadedThisFrame;
        }
        else
        {
            ++it;
        }
    }

    // Load desired chunks up to the per-frame throttle; Loading is promoted
    // on the next frame so streaming never stalls a frame on a full rebuild.
    for (const TerrainChunkKey& key : desired)
    {
        const TerrainChunkState state = GetState(key);
        if (state == TerrainChunkState::Loaded)
        {
            continue;
        }
        if (stats.LoadedThisFrame >= maxLoadsPerFrame)
        {
            m_states[key] = TerrainChunkState::Loading;
            continue;
        }
        if (state == TerrainChunkState::Loading)
        {
            TerrainChunk chunk;
            if (TerrainChunkBuilder::Build(terrain, key, m_config, chunk))
            {
                m_chunks[key] = std::move(chunk);
                m_states[key] = TerrainChunkState::Loaded;
                ++stats.LoadedThisFrame;
            }
            continue;
        }
        TerrainChunk chunk;
        if (TerrainChunkBuilder::Build(terrain, key, m_config, chunk))
        {
            m_chunks[key] = std::move(chunk);
            m_states[key] = TerrainChunkState::Loaded;
            ++stats.LoadedThisFrame;
        }
    }

    stats.LoadedCount = static_cast<uint32_t>(m_chunks.size());
    for (const auto& entry : m_chunks)
    {
        stats.Triangles += entry.second.TriangleCount();
        stats.CollisionTriangles += entry.second.CollisionTriangleCount();
    }
    m_lastStats = stats;
    return stats;
}

const TerrainChunk* TerrainChunkStreamer::FindChunk(
    const TerrainChunkKey& key) const noexcept
{
    const auto it = m_chunks.find(key);
    return it == m_chunks.end() ? nullptr : &it->second;
}

TerrainChunkState TerrainChunkStreamer::GetState(
    const TerrainChunkKey& key) const noexcept
{
    const auto it = m_states.find(key);
    return it == m_states.end() ? TerrainChunkState::Unloaded : it->second;
}

bool TerrainChunkStreamer::BuildHlod(uint32_t hlodLevel,
    const ITerrainQuery& terrain, TerrainChunk& out) const
{
    return TerrainChunkBuilder::BuildHlodMesh(terrain, hlodLevel, m_config, out);
}

void TerrainChunkStreamer::Clear() noexcept
{
    m_states.clear();
    m_chunks.clear();
    m_lastStats = {};
}

} // namespace Aether::World
