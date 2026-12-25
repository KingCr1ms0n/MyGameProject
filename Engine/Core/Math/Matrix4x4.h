#pragma once

#include <array>
#include <cstdint>

#include "Core/Math/Vector3.h"
#include "Core/Math/Vector4.h"

namespace Aether::Math
{

// Row-major 4x4 matrix for row vectors: transformed = v * M.
// The 16 floats are uploaded directly to HLSL `row_major float4x4` cbuffers.
class Matrix4x4
{
public:
    constexpr Matrix4x4() noexcept = default;

    constexpr explicit Matrix4x4(const std::array<float, 16>& elements) noexcept
        : m(elements) {}

    constexpr float& operator[](uint32_t index) noexcept { return m[index]; }
    constexpr float operator[](uint32_t index) const noexcept { return m[index]; }

    constexpr float At(uint32_t row, uint32_t column) const noexcept
    {
        return m[row * 4 + column];
    }
    constexpr float& At(uint32_t row, uint32_t column) noexcept
    {
        return m[row * 4 + column];
    }

    constexpr const float* Data() const noexcept { return m.data(); }
    constexpr float* Data() noexcept { return m.data(); }

    constexpr bool operator==(const Matrix4x4& rhs) const noexcept
    {
        return m == rhs.m;
    }

    // Row-vector composition: result = a * b (apply a first, then b).
    constexpr Matrix4x4 operator*(const Matrix4x4& rhs) const noexcept
    {
        Matrix4x4 result{};
        for (uint32_t row = 0; row < 4; ++row)
        {
            for (uint32_t column = 0; column < 4; ++column)
            {
                float sum = 0.0f;
                for (uint32_t k = 0; k < 4; ++k)
                {
                    sum += At(row, k) * rhs.At(k, column);
                }
                result.At(row, column) = sum;
            }
        }
        return result;
    }

    constexpr Vector4 operator*(const Vector4& v) const noexcept
    {
        return {
            v.X * At(0, 0) + v.Y * At(1, 0) + v.Z * At(2, 0) + v.W * At(3, 0),
            v.X * At(0, 1) + v.Y * At(1, 1) + v.Z * At(2, 1) + v.W * At(3, 1),
            v.X * At(0, 2) + v.Y * At(1, 2) + v.Z * At(2, 2) + v.W * At(3, 2),
            v.X * At(0, 3) + v.Y * At(1, 3) + v.Z * At(2, 3) + v.W * At(3, 3)
        };
    }

    constexpr Vector3 TransformPoint(const Vector3& point) const noexcept
    {
        const Vector4 result = (*this) * Vector4(point, 1.0f);
        return result.XYZ();
    }

    constexpr Vector3 TransformDirection(const Vector3& direction) const noexcept
    {
        const Vector4 result = (*this) * Vector4(direction, 0.0f);
        return result.XYZ();
    }

    constexpr Matrix4x4 Transpose() const noexcept
    {
        Matrix4x4 result{};
        for (uint32_t row = 0; row < 4; ++row)
        {
            for (uint32_t column = 0; column < 4; ++column)
            {
                result.At(row, column) = At(column, row);
            }
        }
        return result;
    }

    // Returns identity when the matrix is singular.
    Matrix4x4 Invert(float epsilon = 1e-8f) const noexcept
    {
        const float m00 = At(0, 0), m01 = At(0, 1), m02 = At(0, 2), m03 = At(0, 3);
        const float m10 = At(1, 0), m11 = At(1, 1), m12 = At(1, 2), m13 = At(1, 3);
        const float m20 = At(2, 0), m21 = At(2, 1), m22 = At(2, 2), m23 = At(2, 3);
        const float m30 = At(3, 0), m31 = At(3, 1), m32 = At(3, 2), m33 = At(3, 3);

        const float s0 = m00 * m11 - m01 * m10;
        const float s1 = m00 * m12 - m02 * m10;
        const float s2 = m00 * m13 - m03 * m10;
        const float s3 = m01 * m12 - m02 * m11;
        const float s4 = m01 * m13 - m03 * m11;
        const float s5 = m02 * m13 - m03 * m12;
        const float c5 = m22 * m33 - m23 * m32;
        const float c4 = m21 * m33 - m23 * m31;
        const float c3 = m21 * m32 - m22 * m31;
        const float c2 = m20 * m33 - m23 * m30;
        const float c1 = m20 * m32 - m22 * m30;
        const float c0 = m20 * m31 - m21 * m30;

        const float det = s0 * c5 - s1 * c4 + s2 * c3 + s3 * c2 - s4 * c1 + s5 * c0;
        if (std::fabs(det) <= epsilon)
        {
            return Identity();
        }
        const float invDet = 1.0f / det;

        return Matrix4x4(std::array<float, 16>{
            (m11 * c5 - m12 * c4 + m13 * c3) * invDet,
            (m02 * c4 - m01 * c5 - m03 * c3) * invDet,
            (m31 * s5 - m32 * s4 + m33 * s3) * invDet,
            (m22 * s4 - m21 * s5 - m23 * s3) * invDet,
            (m12 * c2 - m10 * c5 - m13 * c1) * invDet,
            (m00 * c5 - m02 * c2 + m03 * c1) * invDet,
            (m32 * s2 - m30 * s5 - m33 * s1) * invDet,
            (m20 * s5 - m22 * s2 + m23 * s1) * invDet,
            (m10 * c4 - m11 * c2 + m13 * c0) * invDet,
            (m01 * c2 - m00 * c4 - m03 * c0) * invDet,
            (m30 * s4 - m31 * s2 + m33 * s0) * invDet,
            (m21 * s2 - m20 * s4 - m23 * s0) * invDet,
            (m11 * c1 - m10 * c3 - m12 * c0) * invDet,
            (m00 * c3 - m01 * c1 + m02 * c0) * invDet,
            (m31 * s1 - m30 * s3 - m32 * s0) * invDet,
            (m20 * s3 - m21 * s1 + m22 * s0) * invDet
        });
    }

    // Inverse-transpose of the upper-left 3x3 (normal transformation for
    // non-uniformly scaled models). Translation is discarded.
    Matrix4x4 NormalMatrix() const noexcept
    {
        const Matrix4x4 transposedInverse = Invert().Transpose();
        Matrix4x4 result = Identity();
        for (uint32_t row = 0; row < 3; ++row)
        {
            for (uint32_t column = 0; column < 3; ++column)
            {
                result.At(row, column) = transposedInverse.At(row, column);
            }
        }
        return result;
    }

    static constexpr Matrix4x4 Identity() noexcept
    {
        return Matrix4x4(std::array<float, 16>{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f
        });
    }

    static constexpr Matrix4x4 Translation(float x, float y, float z) noexcept
    {
        return Matrix4x4(std::array<float, 16>{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            x,    y,    z,    1.0f
        });
    }

    static constexpr Matrix4x4 Translation(const Vector3& v) noexcept
    {
        return Translation(v.X, v.Y, v.Z);
    }

    static constexpr Matrix4x4 Scaling(float x, float y, float z) noexcept
    {
        return Matrix4x4(std::array<float, 16>{
            x, 0.0f, 0.0f, 0.0f,
            0.0f, y, 0.0f, 0.0f,
            0.0f, 0.0f, z, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f
        });
    }

    static constexpr Matrix4x4 Scaling(const Vector3& v) noexcept
    {
        return Scaling(v.X, v.Y, v.Z);
    }

    // Left-handed rotations (positive angle rotates +Z toward +Y about X,
    // +X toward +Z about Y, +X toward +Y about Z).
    static inline Matrix4x4 RotationX(float radians) noexcept
    {
        const float c = std::cos(radians);
        const float s = std::sin(radians);
        return Matrix4x4(std::array<float, 16>{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, c,    s,    0.0f,
            0.0f, -s,   c,    0.0f,
            0.0f, 0.0f, 0.0f, 1.0f
        });
    }

    static inline Matrix4x4 RotationY(float radians) noexcept
    {
        const float c = std::cos(radians);
        const float s = std::sin(radians);
        return Matrix4x4(std::array<float, 16>{
            c,    0.0f, -s,   0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            s,    0.0f, c,    0.0f,
            0.0f, 0.0f, 0.0f, 1.0f
        });
    }

    static inline Matrix4x4 RotationZ(float radians) noexcept
    {
        const float c = std::cos(radians);
        const float s = std::sin(radians);
        return Matrix4x4(std::array<float, 16>{
            c,    s,    0.0f, 0.0f,
            -s,   c,    0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f
        });
    }

    // Left-handed perspective projection, depth range [0, 1].
    static inline Matrix4x4 PerspectiveLH(
        float fovYRadians, float aspect, float nearZ, float farZ) noexcept
    {
        const float yScale = 1.0f / std::tan(fovYRadians * 0.5f);
        const float xScale = yScale / aspect;
        const float depthRange = farZ / (farZ - nearZ);
        return Matrix4x4(std::array<float, 16>{
            xScale, 0.0f,  0.0f,         0.0f,
            0.0f,   yScale, 0.0f,         0.0f,
            0.0f,   0.0f,  depthRange,    1.0f,
            0.0f,   0.0f, -nearZ * depthRange, 0.0f
        });
    }

    // Left-handed orthographic projection centered on the origin, depth [0, 1].
    // Used by directional light shadow cameras.
    static inline Matrix4x4 OrthographicLH(
        float width, float height, float nearZ, float farZ) noexcept
    {
        const float invDepth = 1.0f / std::max(farZ - nearZ, 1e-5f);
        return Matrix4x4(std::array<float, 16>{
            2.0f / std::max(width, 1e-5f), 0.0f, 0.0f, 0.0f,
            0.0f, 2.0f / std::max(height, 1e-5f), 0.0f, 0.0f,
            0.0f, 0.0f, invDepth, 0.0f,
            0.0f, 0.0f, -nearZ * invDepth, 1.0f
        });
    }

    static inline Matrix4x4 LookAtLH(
        const Vector3& eye, const Vector3& target, const Vector3& up) noexcept
    {
        const Vector3 zAxis = (target - eye).Normalize();
        Vector3 xAxis = up.Cross(zAxis).Normalize();
        if (xAxis.LengthSquared() <= 1e-8f)
        {
            // Degenerate up vector: pick any perpendicular axis.
            xAxis = Vector3::UnitY().Cross(zAxis);
            if (xAxis.LengthSquared() <= 1e-8f)
            {
                xAxis = Vector3::UnitZ().Cross(zAxis);
            }
            xAxis = xAxis.Normalize();
        }
        const Vector3 yAxis = zAxis.Cross(xAxis).Normalize();

        return Matrix4x4(std::array<float, 16>{
            xAxis.X, yAxis.X, zAxis.X, 0.0f,
            xAxis.Y, yAxis.Y, zAxis.Y, 0.0f,
            xAxis.Z, yAxis.Z, zAxis.Z, 0.0f,
            -xAxis.Dot(eye), -yAxis.Dot(eye), -zAxis.Dot(eye), 1.0f
        });
    }

private:
    std::array<float, 16> m{};
};

inline constexpr Vector4 operator*(const Vector4& v, const Matrix4x4& m) noexcept
{
    return m * v;
}

inline constexpr Vector3 operator*(const Vector3& v, const Matrix4x4& m) noexcept
{
    return m.TransformPoint(v);
}

} // namespace Aether::Math
