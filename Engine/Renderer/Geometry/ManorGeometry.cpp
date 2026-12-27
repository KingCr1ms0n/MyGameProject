#include "Renderer/Geometry/ManorGeometry.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

#include "Core/Math/MathUtils.h"

namespace Aether::Renderer
{

namespace
{

using Math::Vector2;
using Math::Vector3;
using Math::Vector4;

constexpr float kPi = 3.14159265359f;

Vector3 RotateY(const Vector3& v, float yaw) noexcept
{
    const float c = std::cos(yaw);
    const float s = std::sin(yaw);
    // Left-handed Y rotation matching Math::Matrix4x4::RotationY.
    return { v.X * c + v.Z * s, v.Y, -v.X * s + v.Z * c };
}

// D3D12 default rasterizer uses FrontCounterClockwise = FALSE, so a triangle
// is front-facing when cross(p2 - p0, p1 - p0) points along the outward normal.
// This helper enforces that invariant automatically for every generated face.
void AppendTriangle(
    MeshData& data,
    const Vector3& p0, const Vector3& p1, const Vector3& p2,
    const Vector3& outward,
    const Vector2& uv0 = { 0.0f, 1.0f },
    const Vector2& uv1 = { 1.0f, 1.0f },
    const Vector2& uv2 = { 0.5f, 0.0f }) noexcept
{
    const Vector3 geometric = (p2 - p0).Cross(p1 - p0);
    const Vector3 n = outward.Normalize();
    const bool frontFacing = geometric.Dot(n) >= 0.0f;
    const uint32_t base = static_cast<uint32_t>(data.Vertices.size());
    const Vector4 white = Vector4::One();
    data.Vertices.push_back({ p0, n, uv0, {}, white });
    data.Vertices.push_back({ p1, n, uv1, {}, white });
    data.Vertices.push_back({ p2, n, uv2, {}, white });
    if (frontFacing)
    {
        data.Indices.push_back(base + 0);
        data.Indices.push_back(base + 2);
        data.Indices.push_back(base + 1);
    }
    else
    {
        data.Indices.push_back(base + 0);
        data.Indices.push_back(base + 1);
        data.Indices.push_back(base + 2);
    }
}

void AppendQuad(
    MeshData& data,
    const Vector3& p0, const Vector3& p1, const Vector3& p2, const Vector3& p3,
    const Vector3& outward,
    float u0 = 0.0f, float v0 = 0.0f, float u1 = 1.0f, float v1 = 1.0f) noexcept
{
    const Vector2 t0{ u0, v1 };
    const Vector2 t1{ u1, v1 };
    const Vector2 t2{ u1, v0 };
    const Vector2 t3{ u0, v0 };
    AppendTriangle(data, p0, p1, p2, outward, t0, t1, t2);
    AppendTriangle(data, p0, p2, p3, outward, t0, t2, t3);
}

class Builder
{
public:
    MeshData& Slot(ManorMaterialSlot slot) noexcept
    {
        return m_parts[static_cast<uint32_t>(slot)].Data;
    }

    void Triangle(
        ManorMaterialSlot slot,
        const Vector3& p0, const Vector3& p1, const Vector3& p2,
        const Vector3& outward,
        const Vector2& uv0 = { 0.0f, 1.0f },
        const Vector2& uv1 = { 1.0f, 1.0f },
        const Vector2& uv2 = { 0.5f, 0.0f }) noexcept
    {
        AppendTriangle(Slot(slot), p0, p1, p2, outward, uv0, uv1, uv2);
    }

    void Quad(
        ManorMaterialSlot slot,
        const Vector3& p0, const Vector3& p1, const Vector3& p2, const Vector3& p3,
        const Vector3& outward,
        float u0 = 0.0f, float v0 = 0.0f, float u1 = 1.0f, float v1 = 1.0f) noexcept
    {
        AppendQuad(Slot(slot), p0, p1, p2, p3, outward, u0, v0, u1, v1);
    }

    void Box(
        ManorMaterialSlot slot,
        const Vector3& center, const Vector3& halfSize, float yaw = 0.0f) noexcept
    {
        struct Face { Vector3 Normal; Vector3 U; Vector3 V; };
        const Face faces[] = {
            { {  0.0f,  0.0f, -1.0f }, { halfSize.X, 0.0f, 0.0f }, { 0.0f, halfSize.Y, 0.0f } },
            { {  0.0f,  0.0f,  1.0f }, { -halfSize.X, 0.0f, 0.0f }, { 0.0f, halfSize.Y, 0.0f } },
            { {  1.0f,  0.0f,  0.0f }, { 0.0f, 0.0f, halfSize.Z }, { 0.0f, halfSize.Y, 0.0f } },
            { { -1.0f,  0.0f,  0.0f }, { 0.0f, 0.0f, -halfSize.Z }, { 0.0f, halfSize.Y, 0.0f } },
            { {  0.0f,  1.0f,  0.0f }, { halfSize.X, 0.0f, 0.0f }, { 0.0f, 0.0f, halfSize.Z } },
            { {  0.0f, -1.0f,  0.0f }, { halfSize.X, 0.0f, 0.0f }, { 0.0f, 0.0f, -halfSize.Z } }
        };

        MeshData& data = Slot(slot);
        for (const Face& face : faces)
        {
            const Vector3 n = RotateY(face.Normal, yaw);
            const Vector3 u = RotateY(face.U, yaw);
            const Vector3 v = RotateY(face.V, yaw);
            const float uScale = face.U.Length() * 0.5f;
            const float vScale = face.V.Length() * 0.5f;
            AppendQuad(
                data,
                center - u - v, center + u - v,
                center + u + v, center - u + v,
                n, 0.0f, 0.0f, uScale, vScale);
        }
    }

    void Cylinder(
        ManorMaterialSlot slot,
        const Vector3& center, float bottomRadius, float topRadius,
        float height, uint32_t segments = 12) noexcept
    {
        if (segments < 3) return;
        MeshData& data = Slot(slot);
        const float halfH = height * 0.5f;
        const float deltaAngle = 2.0f * kPi / segments;

        for (uint32_t i = 0; i < segments; ++i)
        {
            const float a0 = i * deltaAngle;
            const float a1 = (i + 1) * deltaAngle;
            const float mid = (a0 + a1) * 0.5f;
            const Vector3 outward{ std::sin(mid), 0.0f, std::cos(mid) };
            const Vector3 b0 = center + Vector3{
                std::sin(a0) * bottomRadius, -halfH, std::cos(a0) * bottomRadius };
            const Vector3 b1 = center + Vector3{
                std::sin(a1) * bottomRadius, -halfH, std::cos(a1) * bottomRadius };
            const Vector3 t1 = center + Vector3{
                std::sin(a1) * topRadius, halfH, std::cos(a1) * topRadius };
            const Vector3 t0 = center + Vector3{
                std::sin(a0) * topRadius, halfH, std::cos(a0) * topRadius };
            const float u0 = static_cast<float>(i) / segments;
            const float u1 = static_cast<float>(i + 1) / segments;
            AppendQuad(data, b0, b1, t1, t0, outward, u0, 0.0f, u1, 1.0f);

            if (topRadius > 1e-4f)
            {
                const Vector3 apex = center + Vector3{ 0.0f, halfH, 0.0f };
                AppendTriangle(
                    data, t0, t1, apex, Vector3::UnitY(),
                    { 0.5f, 0.5f }, { 1.0f, 0.5f }, { 0.5f, 1.0f });
            }
            if (bottomRadius > 1e-4f)
            {
                const Vector3 base = center + Vector3{ 0.0f, -halfH, 0.0f };
                AppendTriangle(
                    data, b0, b1, base, -Vector3::UnitY(),
                    { 0.5f, 0.5f }, { 1.0f, 0.5f }, { 0.5f, 1.0f });
            }
        }
    }

    void Cone(
        ManorMaterialSlot slot,
        const Vector3& baseCenter, float radius, float height,
        uint32_t segments = 12) noexcept
    {
        if (segments < 3) return;
        MeshData& data = Slot(slot);
        const Vector3 apex = baseCenter + Vector3{ 0.0f, height, 0.0f };
        const float deltaAngle = 2.0f * kPi / segments;

        for (uint32_t i = 0; i < segments; ++i)
        {
            const float a0 = i * deltaAngle;
            const float a1 = (i + 1) * deltaAngle;
            const float mid = (a0 + a1) * 0.5f;
            // Cone side normal: radial component scaled by height, vertical
            // component by radius (the reciprocal of the slope).
            const Vector3 outward = Vector3{
                std::sin(mid) * height, radius, std::cos(mid) * height }.Normalize();
            const Vector3 p0 = baseCenter + Vector3{
                std::sin(a0) * radius, 0.0f, std::cos(a0) * radius };
            const Vector3 p1 = baseCenter + Vector3{
                std::sin(a1) * radius, 0.0f, std::cos(a1) * radius };
            AppendTriangle(data, p0, p1, apex, outward);
            AppendTriangle(data, p0, p1, baseCenter, -Vector3::UnitY());
        }
    }

    // Symmetric gable roof with two sloped planes and two triangular gable ends.
    // eaveCenter is at the eave height; spanX / spanZ include the overhang.
    void GableRoof(
        ManorMaterialSlot roofSlot, ManorMaterialSlot gableSlot,
        const Vector3& eaveCenter, float spanX, float spanZ,
        float ridgeHeight, bool ridgeAlongX) noexcept
    {
        const float hx = spanX * 0.5f;
        const float hz = spanZ * 0.5f;
        const Vector3 ridge = eaveCenter + Vector3{ 0.0f, ridgeHeight, 0.0f };

        if (ridgeAlongX)
        {
            const Vector3 frontLeft{ eaveCenter.X - hx, eaveCenter.Y, eaveCenter.Z - hz };
            const Vector3 frontRight{ eaveCenter.X + hx, eaveCenter.Y, eaveCenter.Z - hz };
            const Vector3 backLeft{ eaveCenter.X - hx, eaveCenter.Y, eaveCenter.Z + hz };
            const Vector3 backRight{ eaveCenter.X + hx, eaveCenter.Y, eaveCenter.Z + hz };
            const Vector3 ridgeLeft{ eaveCenter.X - hx, ridge.Y, eaveCenter.Z };
            const Vector3 ridgeRight{ eaveCenter.X + hx, ridge.Y, eaveCenter.Z };

            Quad(roofSlot, frontLeft, frontRight, ridgeRight, ridgeLeft,
                { 0.0f, hz, -ridgeHeight }, 0.0f, 0.0f, spanX * 0.25f, 1.0f);
            Quad(roofSlot, backRight, backLeft, ridgeLeft, ridgeRight,
                { 0.0f, hz, ridgeHeight }, 0.0f, 0.0f, spanX * 0.25f, 1.0f);
            Triangle(gableSlot, frontLeft, backLeft, ridgeLeft, -Vector3::UnitX());
            Triangle(gableSlot, backRight, frontRight, ridgeRight, Vector3::UnitX());
        }
        else
        {
            const Vector3 frontLeft{ eaveCenter.X - hx, eaveCenter.Y, eaveCenter.Z - hz };
            const Vector3 frontRight{ eaveCenter.X + hx, eaveCenter.Y, eaveCenter.Z - hz };
            const Vector3 backLeft{ eaveCenter.X - hx, eaveCenter.Y, eaveCenter.Z + hz };
            const Vector3 backRight{ eaveCenter.X + hx, eaveCenter.Y, eaveCenter.Z + hz };
            const Vector3 ridgeFront{ eaveCenter.X, ridge.Y, eaveCenter.Z - hz };
            const Vector3 ridgeBack{ eaveCenter.X, ridge.Y, eaveCenter.Z + hz };

            Quad(roofSlot, frontLeft, ridgeFront, ridgeBack, backLeft,
                { -ridgeHeight, hx, 0.0f }, 0.0f, 0.0f, spanZ * 0.25f, 1.0f);
            Quad(roofSlot, ridgeFront, frontRight, backRight, ridgeBack,
                { ridgeHeight, hx, 0.0f }, 0.0f, 0.0f, spanZ * 0.25f, 1.0f);
            Triangle(gableSlot, frontRight, frontLeft, ridgeFront, -Vector3::UnitZ());
            Triangle(gableSlot, backLeft, backRight, ridgeBack, Vector3::UnitZ());
        }
    }

    void AddWindow(float x, float y, float z, float yaw = 0.0f) noexcept
    {
        const auto at = [&](float lx, float ly, float lz) -> Vector3
        {
            return Vector3{ x, y, z } + RotateY({ lx, ly, lz }, yaw);
        };
        const auto bar = [&](ManorMaterialSlot slot,
                             float lx, float ly, float lz,
                             float hx, float hy, float hz) noexcept
        {
            Box(slot, at(lx, ly, lz), { hx, hy, hz }, yaw);
        };

        // Recessed glass with stone surround, cross mullions, sill and lintel.
        bar(ManorMaterialSlot::Glass, 0.0f, 0.0f, -0.01f, 0.52f, 0.72f, 0.02f);
        bar(ManorMaterialSlot::Trim, -0.58f, 0.0f, -0.05f, 0.07f, 0.80f, 0.08f);
        bar(ManorMaterialSlot::Trim,  0.58f, 0.0f, -0.05f, 0.07f, 0.80f, 0.08f);
        bar(ManorMaterialSlot::Trim, 0.0f,  0.78f, -0.05f, 0.65f, 0.07f, 0.08f);
        bar(ManorMaterialSlot::Trim, 0.0f, -0.78f, -0.05f, 0.65f, 0.07f, 0.08f);
        bar(ManorMaterialSlot::Trim, 0.0f, 0.0f, -0.06f, 0.035f, 0.72f, 0.05f);
        bar(ManorMaterialSlot::Trim, 0.0f, 0.0f, -0.06f, 0.52f, 0.035f, 0.05f);
        bar(ManorMaterialSlot::Trim, 0.0f, -0.90f, -0.12f, 0.72f, 0.08f, 0.16f);
        bar(ManorMaterialSlot::Trim, 0.0f,  0.92f, -0.08f, 0.72f, 0.09f, 0.12f);
    }

    ManorGeometryData Finish()
    {
        ManorGeometryData result;
        bool hasVertex = false;
        for (uint32_t i = 0; i < kManorMaterialSlotCount; ++i)
        {
        result.Parts[i].Slot = static_cast<ManorMaterialSlot>(i);
        MeshData& data = m_parts[i].Data;
        if (!data.Vertices.empty())
        {
            MeshFactory::ComputeTangents(data);
            result.VertexCount += static_cast<uint32_t>(data.Vertices.size());
            result.TriangleCount += static_cast<uint32_t>(data.Indices.size() / 3);
        }
        result.Parts[i].Data = std::move(data);
        for (const Vertex& vertex : result.Parts[i].Data.Vertices)
            {
                if (!hasVertex)
                {
                    result.BoundsMin = vertex.Position;
                    result.BoundsMax = vertex.Position;
                    hasVertex = true;
                }
                else
                {
                    result.BoundsMin.X = std::min(result.BoundsMin.X, vertex.Position.X);
                    result.BoundsMin.Y = std::min(result.BoundsMin.Y, vertex.Position.Y);
                    result.BoundsMin.Z = std::min(result.BoundsMin.Z, vertex.Position.Z);
                    result.BoundsMax.X = std::max(result.BoundsMax.X, vertex.Position.X);
                    result.BoundsMax.Y = std::max(result.BoundsMax.Y, vertex.Position.Y);
                    result.BoundsMax.Z = std::max(result.BoundsMax.Z, vertex.Position.Z);
                }
            }
        }
        return result;
    }

private:
    std::array<ManorPartMesh, kManorMaterialSlotCount> m_parts;
};

void BuildGround(Builder& b)
{
    b.Box(ManorMaterialSlot::Lawn,   { 0.0f, -0.10f, 0.0f }, { 45.0f, 0.10f, 45.0f });
    b.Box(ManorMaterialSlot::Gravel, { 0.0f, 0.01f, -10.5f }, { 11.0f, 0.01f, 8.0f });
    // Stone terrace surrounding the house with a front balcony edge.
    b.Box(ManorMaterialSlot::Stone,  { 0.0f, 0.15f, 0.5f }, { 9.2f, 0.15f, 6.2f });
    b.Box(ManorMaterialSlot::Trim,   { 0.0f, 0.31f, -5.55f }, { 9.2f, 0.05f, 0.18f });
}

void BuildMainHouse(Builder& b)
{
    // Plinth, main masonry body, cornice and gabled slate roof.
    b.Box(ManorMaterialSlot::Stone, { 0.0f, 0.45f, 2.0f }, { 7.4f, 0.30f, 4.3f });
    b.Box(ManorMaterialSlot::Stone, { 0.0f, 3.75f, 2.0f }, { 7.0f, 3.00f, 4.0f });
    b.Box(ManorMaterialSlot::Trim,  { 0.0f, 6.85f, 2.0f }, { 7.25f, 0.14f, 4.25f });
    b.GableRoof(ManorMaterialSlot::Roof, ManorMaterialSlot::Stone,
        { 0.0f, 6.85f, 2.0f }, 15.0f, 9.0f, 2.6f, true);
    // Fascia boards close the underside of the roof overhang when viewed from
    // below the eaves (roof planes are single-sided).
    b.Box(ManorMaterialSlot::Trim, { 0.0f, 6.82f, -2.48f }, { 7.50f, 0.18f, 0.08f });
    b.Box(ManorMaterialSlot::Trim, { 0.0f, 6.82f,  6.48f }, { 7.50f, 0.18f, 0.08f });

    // Twin chimneys with sandstone caps.
    for (const float x : { -4.8f, 4.8f })
    {
        b.Box(ManorMaterialSlot::Stone, { x, 9.40f, 3.2f }, { 0.45f, 2.30f, 0.45f });
        b.Box(ManorMaterialSlot::Trim,  { x, 11.75f, 3.2f }, { 0.60f, 0.12f, 0.60f });
    }

    // Front facade windows (two storeys, leaving the central portico clear).
    for (const float y : { 2.25f, 4.95f })
    {
        for (const float x : { -5.4f, -3.5f, 3.5f, 5.4f })
        {
            b.AddWindow(x, y, -2.0f);
        }
        for (const float x : { -5.0f, -2.5f, 0.0f, 2.5f, 5.0f })
        {
            b.AddWindow(x, y, 6.0f, kPi);
        }
    }
    for (const float y : { 2.25f, 4.95f })
    {
        for (const float z : { 0.4f, 3.6f })
        {
            b.AddWindow(-7.0f, y, z,  kPi * 0.5f);
            b.AddWindow( 7.0f, y, z, -kPi * 0.5f);
        }
    }
}

void BuildWings(Builder& b)
{
    for (const float side : { -1.0f, 1.0f })
    {
        const float cx = side * 9.2f;
        b.Box(ManorMaterialSlot::Stone, { cx, 0.45f, 2.5f }, { 2.8f, 0.30f, 3.3f });
        b.Box(ManorMaterialSlot::Stone, { cx, 3.00f, 2.5f }, { 2.6f, 2.25f, 3.1f });
        b.Box(ManorMaterialSlot::Trim,  { cx, 5.35f, 2.5f }, { 2.8f, 0.12f, 3.3f });
        b.GableRoof(ManorMaterialSlot::Roof, ManorMaterialSlot::Stone,
            { cx, 5.33f, 2.5f }, 5.8f, 6.8f, 1.85f, false);
        b.Box(ManorMaterialSlot::Trim, { cx - 2.88f, 5.30f, 2.5f }, { 0.08f, 0.18f, 3.40f });
        b.Box(ManorMaterialSlot::Trim, { cx + 2.88f, 5.30f, 2.5f }, { 0.08f, 0.18f, 3.40f });

        for (const float y : { 2.05f, 3.95f })
        {
            b.AddWindow(cx - 1.25f, y, -0.6f);
            b.AddWindow(cx + 1.25f, y, -0.6f);
            b.AddWindow(cx - 1.25f, y, 5.6f, kPi);
            b.AddWindow(cx + 1.25f, y, 5.6f, kPi);
        }
    }
}

void BuildPorticoAndEntrance(Builder& b)
{
    // Four-column classical portico with base, shaft, capital, entablature
    // and triangular pediment.
    for (const float x : { -2.4f, -0.8f, 0.8f, 2.4f })
    {
        b.Box(ManorMaterialSlot::Trim, { x, 0.85f, -3.4f }, { 0.36f, 0.10f, 0.36f });
        b.Cylinder(ManorMaterialSlot::Trim, { x, 3.10f, -3.4f }, 0.27f, 0.23f, 4.30f, 14);
        b.Box(ManorMaterialSlot::Trim, { x, 5.40f, -3.4f }, { 0.38f, 0.12f, 0.38f });
    }
    b.Box(ManorMaterialSlot::Trim, { 0.0f, 5.72f, -3.4f }, { 3.15f, 0.24f, 0.75f });
    b.GableRoof(ManorMaterialSlot::Trim, ManorMaterialSlot::Trim,
        { 0.0f, 5.96f, -3.4f }, 6.6f, 1.6f, 1.25f, true);
    b.Box(ManorMaterialSlot::Trim, { 0.0f, 5.93f, -4.18f }, { 3.30f, 0.16f, 0.07f });

    // Entrance door, frame and fanlight.
    b.Box(ManorMaterialSlot::Wood,  { 0.0f, 2.15f, -2.07f }, { 0.98f, 1.40f, 0.04f });
    b.Box(ManorMaterialSlot::Trim,  { 0.0f, 3.63f, -2.10f }, { 1.20f, 0.11f, 0.09f });
    b.Box(ManorMaterialSlot::Trim,  { -1.10f, 2.15f, -2.10f }, { 0.10f, 1.48f, 0.09f });
    b.Box(ManorMaterialSlot::Trim,  {  1.10f, 2.15f, -2.10f }, { 0.10f, 1.48f, 0.09f });
    b.Box(ManorMaterialSlot::Glass, { 0.0f, 4.28f, -2.04f }, { 0.90f, 0.30f, 0.02f });
    b.Box(ManorMaterialSlot::Trim,  { 0.0f, 4.62f, -2.10f }, { 1.05f, 0.08f, 0.09f });

    // Broad stone steps from the gravel court up to the plinth.
    for (uint32_t i = 0; i < 5; ++i)
    {
        const float top = 0.15f * static_cast<float>(i + 1);
        const float z = -4.90f + 0.55f * static_cast<float>(i);
        b.Box(ManorMaterialSlot::Stone, { 0.0f, top * 0.5f, z }, { 2.85f, top * 0.5f, 0.28f });
    }

    // Terrace balustrade on both sides of the stairs.
    for (const float side : { -1.0f, 1.0f })
    {
        const float xStart = side * 3.05f;
        const float xEnd = side * 9.05f;
        const float xMid = (xStart + xEnd) * 0.5f;
        const float halfSpan = std::fabs(xEnd - xStart) * 0.5f;
        b.Box(ManorMaterialSlot::Trim, { xMid, 0.47f, -5.45f }, { halfSpan, 0.07f, 0.10f });
        b.Box(ManorMaterialSlot::Trim, { xMid, 0.92f, -5.45f }, { halfSpan, 0.08f, 0.12f });
        for (float x = xStart; std::fabs(x) <= 9.05f; x += side * 0.50f)
        {
            b.Cylinder(ManorMaterialSlot::Trim,
                { x, 0.70f, -5.45f }, 0.055f, 0.045f, 0.36f, 8);
        }
        b.Box(ManorMaterialSlot::Trim, { side * 9.05f, 0.68f, -5.45f }, { 0.13f, 0.30f, 0.13f });
    }
}

void BuildGarden(Builder& b)
{
    // Clipped hedges framing the approach.
    for (const float side : { -1.0f, 1.0f })
    {
        b.Box(ManorMaterialSlot::Foliage, { side * 11.2f, 0.55f, -10.5f },
            { 0.50f, 0.55f, 7.5f });
        b.Box(ManorMaterialSlot::Trim, { side * 11.2f, 0.30f, -10.5f },
            { 0.58f, 0.05f, 7.6f });
    }

    // Four cypress trees with stone planters.
    for (const float x : { -13.2f, 13.2f })
    {
        for (const float z : { -6.0f, -16.0f })
        {
            b.Box(ManorMaterialSlot::Trim, { x, 0.22f, z }, { 0.72f, 0.22f, 0.72f });
            b.Cylinder(ManorMaterialSlot::Wood, { x, 1.35f, z }, 0.16f, 0.12f, 2.0f, 10);
            b.Cone(ManorMaterialSlot::Foliage, { x, 1.80f, z }, 1.15f, 3.8f, 12);
        }
    }

    // Warm glowing lanterns flanking the steps (feeds Bloom and local lights).
    for (const float x : { -3.6f, 3.6f })
    {
        b.Box(ManorMaterialSlot::Stone, { x, 0.85f, -4.75f }, { 0.22f, 0.85f, 0.22f });
        b.Box(ManorMaterialSlot::LanternGlow, { x, 1.92f, -4.75f }, { 0.22f, 0.22f, 0.22f });
        b.Box(ManorMaterialSlot::Trim, { x, 2.23f, -4.75f }, { 0.32f, 0.09f, 0.32f });
    }
}

} // namespace

const std::array<ManorMaterialDesc, kManorMaterialSlotCount>& ManorGeometry::GetMaterials()
{
    static const std::array<ManorMaterialDesc, kManorMaterialSlotCount> materials = {{
        { "Limestone",       { 0.66f, 0.61f, 0.52f, 1.0f }, 0.00f, 0.88f, {}, 0.0f },
        { "SlateRoof",       { 0.17f, 0.21f, 0.27f, 1.0f }, 0.02f, 0.62f, {}, 0.0f },
        { "SandstoneTrim",   { 0.80f, 0.76f, 0.66f, 1.0f }, 0.00f, 0.65f, {}, 0.0f },
        { "DarkWood",        { 0.20f, 0.11f, 0.06f, 1.0f }, 0.00f, 0.55f, {}, 0.0f },
        { "WindowGlass",     { 0.06f, 0.10f, 0.15f, 1.0f }, 0.25f, 0.08f, {}, 0.0f },
        { "Lawn",            { 0.15f, 0.23f, 0.11f, 1.0f }, 0.00f, 0.95f, {}, 0.0f },
        { "Gravel",          { 0.43f, 0.39f, 0.33f, 1.0f }, 0.00f, 0.92f, {}, 0.0f },
        { "GardenFoliage",   { 0.09f, 0.21f, 0.08f, 1.0f }, 0.00f, 0.85f, {}, 0.0f },
        { "LanternGlow",     { 1.00f, 0.72f, 0.36f, 1.0f }, 0.00f, 0.30f,
                             { 1.0f, 0.58f, 0.22f, 1.0f }, 3.5f }
    }};
    return materials;
}

ManorGeometryData ManorGeometry::Build()
{
    Builder builder;
    BuildGround(builder);
    BuildMainHouse(builder);
    BuildWings(builder);
    BuildPorticoAndEntrance(builder);
    BuildGarden(builder);
    return builder.Finish();
}

} // namespace Aether::Renderer
