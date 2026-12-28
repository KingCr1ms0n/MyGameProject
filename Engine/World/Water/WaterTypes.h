#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "Core/Math/Vector2.h"
#include "Core/Math/Vector3.h"

namespace Aether::World
{

// OW-014: four deterministic Gerstner wave components. Direction is in the
// horizontal XZ plane and is normalized during sampling.
struct WaterWave
{
    Math::Vector2 Direction{ 1.0f, 0.0f };
    float Amplitude = 0.10f;
    float Wavelength = 12.0f;
    float Speed = 1.0f;
    float Steepness = 0.35f;
};

struct WaterWaveParams
{
    std::array<WaterWave, 4> Waves;
    float WaterLevel = 0.0f;
    float TimeSeconds = 0.0f;

    WaterWaveParams()
    {
        Waves[0] = { { 1.0f, 0.0f }, 0.12f, 16.0f, 1.0f, 0.35f };
        Waves[1] = { { 0.6f, 0.8f }, 0.07f, 9.0f, 1.1f, 0.25f };
        Waves[2] = { { -0.5f, 0.866f }, 0.04f, 5.5f, 1.25f, 0.18f };
        Waves[3] = { { 0.866f, -0.5f }, 0.02f, 3.2f, 1.35f, 0.12f };
    }
};

struct WaterConfig
{
    float CellSize = 64.0f;
    float WaterLevel = 0.0f;
    float MaxCullDistance = 240.0f;
    float ShallowDepth = 2.5f;
    float FoamWidth = 1.5f;
    float BuoyancyDensity = 1025.0f;
    float BuoyancyLinearDrag = 0.35f;
    uint32_t CellSegments = 8u;
    uint32_t MaxActiveCells = 64u;
    bool ClampToShore = true;
    WaterWaveParams Waves;
};

struct WaterCell
{
    uint32_t CellId = 0;
    int32_t CellX = 0;
    int32_t CellZ = 0;
    Math::Vector2 Origin{ 0.0f, 0.0f };
    float Size = 64.0f;
    bool HasWater = false;
    uint32_t VertexCount = 0;
    uint32_t TriangleCount = 0;
};

// 48-byte GPU-ready vertex layout matching Water.hlsl.
struct WaterVertex
{
    Math::Vector3 Position{ 0.0f, 0.0f, 0.0f };
    float Depth = 0.0f;            // water surface height - terrain height
    Math::Vector3 Normal{ 0.0f, 1.0f, 0.0f };
    float Foam = 0.0f;             // shoreline + wave crest foam [0,1]
    Math::Vector2 UV{ 0.0f, 0.0f };
    float WaveHeight = 0.0f;
    float Pad = 0.0f;
};
static_assert(sizeof(WaterVertex) == 48, "WaterVertex layout mismatch");

struct WaterMeshData
{
    std::vector<WaterVertex> Vertices;
    std::vector<uint32_t> Indices;
    std::vector<WaterCell> Cells;
    float WaterLevel = 0.0f;
    float TimeSeconds = 0.0f;

    bool IsEmpty() const noexcept { return Indices.empty(); }
    void Clear() noexcept
    {
        Vertices.clear();
        Indices.clear();
        Cells.clear();
    }
};

struct WaterStats
{
    uint32_t ActiveCellCount = 0;
    uint32_t WaterCellCount = 0;
    uint32_t VertexCount = 0;
    uint32_t TriangleCount = 0;
    uint32_t ShoreVertexCount = 0;
    float MaxDepth = 0.0f;
};

struct WaterBuoyancyResult
{
    float SubmersionRatio = 0.0f;
    float WaterSurfaceHeight = 0.0f;
    Math::Vector3 Displacement{ 0.0f, 0.0f, 0.0f };
    Math::Vector3 Force{ 0.0f, 0.0f, 0.0f };
    Math::Vector3 WaveNormal{ 0.0f, 1.0f, 0.0f };
    bool IsSubmerged = false;
};

} // namespace Aether::World
