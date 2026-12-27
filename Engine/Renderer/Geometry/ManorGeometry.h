#pragma once

#include <array>
#include <cstdint>

#include "Core/Math/Vector3.h"
#include "Core/Math/Vector4.h"
#include "Renderer/Geometry/Mesh.h"

namespace Aether::Renderer
{

// Material slots for the procedurally generated manor. Each slot maps to one
// GPU Mesh + PBRMaterial, keeping the whole estate at a single-digit draw call
// count while still exercising multiple PBR materials and the Stage 7 deferred
// GBuffer path.
enum class ManorMaterialSlot : uint32_t
{
    Stone = 0,
    Roof,
    Trim,
    Wood,
    Glass,
    Lawn,
    Gravel,
    Foliage,
    LanternGlow,
    Count
};

inline constexpr uint32_t kManorMaterialSlotCount =
    static_cast<uint32_t>(ManorMaterialSlot::Count);

struct ManorMaterialDesc
{
    const char* Name = nullptr;
    Math::Vector4 BaseColor = Math::Vector4::One();
    float Metallic = 0.0f;
    float Roughness = 0.5f;
    Math::Vector4 EmissiveColor = Math::Vector4::Zero();
    float EmissiveIntensity = 0.0f;
};

struct ManorPartMesh
{
    ManorMaterialSlot Slot = ManorMaterialSlot::Stone;
    MeshData Data;
};

struct ManorGeometryData
{
    std::array<ManorPartMesh, kManorMaterialSlotCount> Parts;
    uint32_t VertexCount = 0;
    uint32_t TriangleCount = 0;
    Math::Vector3 BoundsMin = Math::Vector3::Zero();
    Math::Vector3 BoundsMax = Math::Vector3::Zero();
};

// Pure CPU geometry generation for a classical country manor (central block,
// two wings, portico, gable roofs, chimneys, windows, terrace, stairs, garden
// and lanterns). Has no RHI dependency so winding / normals can be unit tested.
class ManorGeometry
{
public:
    static const std::array<ManorMaterialDesc, kManorMaterialSlotCount>& GetMaterials();
    static ManorGeometryData Build();
};

} // namespace Aether::Renderer
