#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "World/Terrain/Chunk/TerrainChunk.h"

namespace Aether::World
{

class ITerrainQuery;

enum class TerrainChunkState : uint8_t
{
    Unloaded,
    Loading,
    Loaded
};

struct TerrainChunkStreamStats
{
    uint32_t LoadedCount = 0;
    uint32_t LoadedThisFrame = 0;
    uint32_t UnloadedThisFrame = 0;
    uint64_t Triangles = 0;
    uint64_t CollisionTriangles = 0;
};

// Chunk-level load/unload state machine with per-frame load throttling and
// HLOD merged mesh generation.
class TerrainChunkStreamer
{
public:
    explicit TerrainChunkStreamer(TerrainChunkConfig config = {});

    const TerrainChunkConfig& GetConfig() const noexcept { return m_config; }
    void SetConfig(const TerrainChunkConfig& config) noexcept { m_config = config; }

    TerrainChunkStreamStats Update(const std::vector<TerrainChunkKey>& desired,
        const ITerrainQuery& terrain, uint32_t maxLoadsPerFrame = 4);

    const TerrainChunk* FindChunk(const TerrainChunkKey& key) const noexcept;
    TerrainChunkState GetState(const TerrainChunkKey& key) const noexcept;
    const std::unordered_map<TerrainChunkKey, TerrainChunk>& GetLoadedChunks() const noexcept
    {
        return m_chunks;
    }
    const TerrainChunkStreamStats& GetLastStats() const noexcept { return m_lastStats; }

    // Generates a single merged coarse mesh; triangle count decreases as level rises.
    bool BuildHlod(uint32_t hlodLevel, const ITerrainQuery& terrain,
        TerrainChunk& out) const;

    void Clear() noexcept;

private:
    TerrainChunkConfig m_config;
    std::unordered_map<TerrainChunkKey, TerrainChunkState> m_states;
    std::unordered_map<TerrainChunkKey, TerrainChunk> m_chunks;
    TerrainChunkStreamStats m_lastStats;
};

} // namespace Aether::World
