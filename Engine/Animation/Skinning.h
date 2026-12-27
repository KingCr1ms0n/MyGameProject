#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector3.h"
#include "Core/Math/Vector4.h"

namespace Aether::Animation
{

// Up to four joint influences per vertex, matching glTF 2.0 JOINTS_0/WEIGHTS_0.
struct SkinVertexWeights
{
    std::array<uint32_t, 4> JointIndices{ 0, 0, 0, 0 };
    std::array<float, 4> Weights{ 1.0f, 0.0f, 0.0f, 0.0f };
};

// Deforms vertex positions, normals and tangents in place using linear blend
// skinning. Works on any vertex struct exposing Position, Normal and Tangent
// (e.g. Renderer::Vertex), keeping AetherAnimation independent of the renderer.
template <typename VertexT>
bool DeformVertices(
    std::vector<VertexT>& vertices,
    const std::vector<SkinVertexWeights>& weights,
    const std::vector<Math::Matrix4x4>& skinningMatrices) noexcept
{
    if (vertices.size() != weights.size() || skinningMatrices.empty())
    {
        return false;
    }
    for (std::size_t i = 0; i < vertices.size(); ++i)
    {
        const SkinVertexWeights& w = weights[i];
        VertexT& vertex = vertices[i];

        float total = 0.0f;
        for (float value : w.Weights)
        {
            total += value;
        }
        if (total <= 1e-6f)
        {
            continue;
        }
        const float invTotal = 1.0f / total;

        Math::Vector3 position{};
        Math::Vector3 normal{};
        Math::Vector3 tangent{};
        for (uint32_t k = 0; k < 4; ++k)
        {
            const float weight = w.Weights[k] * invTotal;
            if (weight <= 1e-6f || w.JointIndices[k] >= skinningMatrices.size())
            {
                continue;
            }
            const Math::Matrix4x4& m = skinningMatrices[w.JointIndices[k]];
            position = position + m.TransformPoint(vertex.Position) * weight;
            normal = normal + m.TransformDirection(vertex.Normal) * weight;
            tangent = tangent + m.TransformDirection(vertex.Tangent.XYZ()) * weight;
        }
        vertex.Position = position;
        const float normalLen = normal.Length();
        vertex.Normal = normalLen > 1e-6f ? normal * (1.0f / normalLen) : Math::Vector3::UnitY();
        const float tangentLen = tangent.Length();
        vertex.Tangent = tangentLen > 1e-6f
            ? Math::Vector4(tangent * (1.0f / tangentLen), vertex.Tangent.W)
            : Math::Vector4(Math::Vector3::UnitX(), vertex.Tangent.W);
    }
    return true;
}

// Convenience overload: deforms a copy of the bind-pose vertex buffer.
template <typename VertexT>
bool DeformVertexBuffer(
    const std::vector<VertexT>& restVertices,
    const std::vector<SkinVertexWeights>& weights,
    const std::vector<Math::Matrix4x4>& skinningMatrices,
    std::vector<VertexT>& outVertices) noexcept
{
    outVertices = restVertices;
    return DeformVertices(outVertices, weights, skinningMatrices);
}

} // namespace Aether::Animation
