#pragma once

#include <array>
#include <cstdint>

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector4.h"
#include "RHI/RHITypes.h"

namespace Aether::Renderer
{

class Mesh;
class PBRMaterial;

// OW-012: generic GPU instancing types. The layout of InstanceBufferData is
// intentionally kept bit-compatible with Stage 11 GpuCullingInstanceData so the
// existing GpuCulling.hlsl / GpuDriven.hlsl shaders and golden images remain
// byte-for-byte valid while new instance types use the same buffer contract.
enum class InstanceType : uint32_t
{
    StaticMesh = 0,
    Vegetation = 1,
    Rock = 2,
    Water = 3,
    Road = 4,
    Custom = 5,
    Count = 6
};

struct InstanceCullingRule
{
    bool Enabled = true;
    float MaxDistance = 150.0f;
    float ScreenSizeThreshold = 0.0f;
    bool CastShadow = true;
};

struct InstanceCullingConfig
{
    // Global fallback applied to every type.
    InstanceCullingRule DefaultRule;
    std::array<InstanceCullingRule, static_cast<std::size_t>(InstanceType::Count)> TypeRules;

    InstanceCullingConfig() noexcept
    {
        TypeRules.fill(DefaultRule);
    }

    const InstanceCullingRule& RuleFor(InstanceType type) const noexcept
    {
        return TypeRules[static_cast<std::size_t>(type)];
    }
    InstanceCullingRule& RuleFor(InstanceType type) noexcept
    {
        return TypeRules[static_cast<std::size_t>(type)];
    }
};

struct InstanceSource
{
    const Mesh* Geometry = nullptr;
    const PBRMaterial* Material = nullptr;
    Math::Matrix4x4 Model;
    Math::Matrix4x4 NormalMatrix;
    Math::Vector4 BaseColor = Math::Vector4::One();
    Math::Vector4 Bounds{ 0.0f, 0.0f, 0.0f, 0.5f }; // xyz = world center, w = radius
    InstanceType Type = InstanceType::StaticMesh;
    uint32_t CellId = 0;
    bool CastShadow = true;
};

struct InstanceBatchKey
{
    const Mesh* Geometry = nullptr;
    const PBRMaterial* Material = nullptr;
    InstanceType Type = InstanceType::StaticMesh;

    friend constexpr bool operator==(InstanceBatchKey, InstanceBatchKey) noexcept = default;
    friend constexpr auto operator<=>(InstanceBatchKey, InstanceBatchKey) noexcept = default;
};

struct InstanceBatch
{
    InstanceBatchKey Key;
    uint32_t Offset = 0;
    uint32_t Count = 0;
    uint32_t IndexCount = 0;
    uint32_t FirstIndex = 0;
};

// 176 bytes, matches GpuCulling.hlsl GpuInstanceData and GpuDriven.hlsl.
struct InstanceBufferData
{
    Math::Matrix4x4 World;
    Math::Matrix4x4 NormalMatrix;
    Math::Vector4 BaseColor;
    Math::Vector4 Bounds;
    uint32_t GroupIndex = 0;
    uint32_t IndexCount = 0;
    uint32_t FirstIndex = 0;
    uint32_t VertexCount = 0;
};
static_assert(sizeof(InstanceBufferData) == 176,
    "InstanceBufferData layout mismatch with GpuInstanceData");

// 20 bytes, matches D3D12_DRAW_INDEXED_ARGUMENTS / RHIIndirectDrawIndexedArgs.
using IndirectDrawCommand = RHI::RHIIndirectDrawIndexedArgs;
static_assert(sizeof(IndirectDrawCommand) == 20,
    "IndirectDrawCommand layout mismatch");

} // namespace Aether::Renderer
