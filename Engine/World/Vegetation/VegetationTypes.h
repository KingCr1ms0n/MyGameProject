#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector3.h"
#include "Core/Math/Vector4.h"
#include "Renderer/Instancing/InstanceTypes.h"

namespace Aether::World
{

// OW-013: deterministic open-world vegetation system. Uses ITerrainQuery for
// height/normal/slope queries and OW-012 InstanceBatch/InstanceType for
// renderer-agnostic batching (header-only dependency, no AetherRenderer link).
enum class VegetationBiome : uint32_t
{
    Grassland = 0,
    Forest = 1,
    Alpine = 2,
    Wetland = 3,
    Desert = 4,
    Count = 5
};

struct VegetationSpecies
{
    uint32_t Id = 0;
    const char* Name = "Unnamed";
    VegetationBiome Biome = VegetationBiome::Grassland;
    Renderer::InstanceType InstanceType = Renderer::InstanceType::Vegetation;
    const Renderer::Mesh* Geometry = nullptr;
    const Renderer::PBRMaterial* Material = nullptr;
    float Density = 0.5f;       // probability multiplier in [0, 1]
    float MinHeight = -1000.0f;
    float MaxHeight = 1000.0f;
    float MaxSlopeDegrees = 45.0f;
    float ScaleMin = 0.8f;
    float ScaleMax = 1.2f;
    float LodNear = 32.0f;
    float LodFar = 96.0f;
    float WindStrength = 0.25f;
    bool Collidable = false;
    bool Interactable = false;
    bool CastShadow = true;
};

struct VegetationWindParams
{
    float TimeSeconds = 0.0f;
    float Strength = 1.0f;
    float Frequency = 1.7f;
    Math::Vector3 Direction{ 1.0f, 0.0f, 0.3f };
};

struct VegetationInstance
{
    Math::Vector3 Position{ 0.0f, 0.0f, 0.0f };
    float Yaw = 0.0f;
    float Scale = 1.0f;
    float WindPhase = 0.0f;
    float LodAlpha = 1.0f;       // 1 = full detail, 0 = coarse/crossfaded
    uint32_t SpeciesIndex = 0;
    uint32_t CellId = 0;
    bool Collidable = false;
    bool Interactable = false;
};

struct VegetationBatch
{
    Renderer::InstanceBatchKey Key;
    uint32_t CellId = 0;
    uint32_t LodLevel = 0;
    uint32_t Offset = 0;
    uint32_t Count = 0;
};

struct VegetationStats
{
    uint32_t ActiveCells = 0;
    uint32_t InstanceCount = 0;
    uint32_t BatchCount = 0;
    uint32_t CollidableCount = 0;
    uint32_t InteractableCount = 0;
    uint32_t DrawCallCount = 0;
};

} // namespace Aether::World
