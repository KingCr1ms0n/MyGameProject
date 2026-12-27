#include <gtest/gtest.h>

#include <cmath>

#include "Renderer/Geometry/ManorGeometry.h"

namespace
{

using namespace Aether::Renderer;
using Aether::Math::Vector3;

TEST(ManorGeometryTests, BuildsAllMaterialSlotsWithValidBounds)
{
    const ManorGeometryData geometry = ManorGeometry::Build();
    EXPECT_GT(geometry.VertexCount, 1000u);
    EXPECT_GT(geometry.TriangleCount, 500u);
    for (uint32_t i = 0; i < kManorMaterialSlotCount; ++i)
    {
        EXPECT_FALSE(geometry.Parts[i].Data.Vertices.empty()) << "Slot " << i;
        EXPECT_FALSE(geometry.Parts[i].Data.Indices.empty()) << "Slot " << i;
        EXPECT_EQ(geometry.Parts[i].Slot, static_cast<ManorMaterialSlot>(i));
    }

    // Estate spans main house, both wings, terrace and garden approach.
    EXPECT_LT(geometry.BoundsMin.X, -12.0f);
    EXPECT_GT(geometry.BoundsMax.X, 12.0f);
    EXPECT_LT(geometry.BoundsMin.Z, -16.0f);
    EXPECT_GT(geometry.BoundsMax.Z, 6.0f);
    EXPECT_GT(geometry.BoundsMax.Y, 11.0f);
    EXPECT_NEAR(geometry.BoundsMin.Y, -0.2f, 0.05f);

    uint32_t totalVertices = 0;
    uint32_t totalTriangles = 0;
    for (const auto& part : geometry.Parts)
    {
        totalVertices += static_cast<uint32_t>(part.Data.Vertices.size());
        totalTriangles += static_cast<uint32_t>(part.Data.Indices.size() / 3);
    }
    EXPECT_EQ(totalVertices, geometry.VertexCount);
    EXPECT_EQ(totalTriangles, geometry.TriangleCount);
}

TEST(ManorGeometryTests, AllTrianglesAreFrontFacingWithUnitNormalsAndTangents)
{
    const ManorGeometryData geometry = ManorGeometry::Build();
    uint32_t checkedTriangles = 0;

    for (const auto& part : geometry.Parts)
    {
        const auto& vertices = part.Data.Vertices;
        const auto& indices = part.Data.Indices;
        ASSERT_EQ(indices.size() % 3, 0u);

        for (const Vertex& vertex : vertices)
        {
            EXPECT_TRUE(std::isfinite(vertex.Position.X));
            EXPECT_TRUE(std::isfinite(vertex.Position.Y));
            EXPECT_TRUE(std::isfinite(vertex.Position.Z));
            EXPECT_NEAR(vertex.Normal.Length(), 1.0f, 1e-3f);
            const Vector3 tangent{ vertex.Tangent.X, vertex.Tangent.Y, vertex.Tangent.Z };
            EXPECT_NEAR(tangent.Length(), 1.0f, 1e-3f);
            EXPECT_NEAR(std::fabs(vertex.Tangent.W), 1.0f, 1e-3f);
        }

        for (std::size_t i = 0; i + 2 < indices.size(); i += 3)
        {
            ASSERT_LT(indices[i], vertices.size());
            ASSERT_LT(indices[i + 1], vertices.size());
            ASSERT_LT(indices[i + 2], vertices.size());
            const Vertex& v0 = vertices[indices[i]];
            const Vertex& v1 = vertices[indices[i + 1]];
            const Vertex& v2 = vertices[indices[i + 2]];
            // D3D12 FrontCounterClockwise=FALSE: (v1-v0) x (v2-v0) is the
            // front-facing normal and must agree with the stored normal.
            const Vector3 faceNormal = (v1.Position - v0.Position)
                .Cross(v2.Position - v0.Position).Normalize();
            EXPECT_GT(faceNormal.Dot(v0.Normal), 0.999f)
                << "Back-facing triangle in slot "
                << static_cast<uint32_t>(part.Slot) << " at index " << i;
            ++checkedTriangles;
        }
    }
    EXPECT_EQ(checkedTriangles, geometry.TriangleCount);
}

TEST(ManorGeometryTests, MaterialsUseDistinctPBRParameters)
{
    const auto& materials = ManorGeometry::GetMaterials();
    EXPECT_EQ(materials.size(), kManorMaterialSlotCount);
    EXPECT_NE(materials[static_cast<uint32_t>(ManorMaterialSlot::Stone)].Name, nullptr);
    EXPECT_GT(materials[static_cast<uint32_t>(ManorMaterialSlot::Glass)].Metallic, 0.0f);
    EXPECT_LT(materials[static_cast<uint32_t>(ManorMaterialSlot::Glass)].Roughness, 0.2f);
    EXPECT_GT(materials[static_cast<uint32_t>(ManorMaterialSlot::LanternGlow)].EmissiveIntensity, 0.0f);
}

} // namespace
