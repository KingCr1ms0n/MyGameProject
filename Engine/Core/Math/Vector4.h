#pragma once

#include "Core/Math/MathUtils.h"
#include "Core/Math/Vector3.h"

namespace Aether::Math
{

struct Vector4
{
    float X = 0.0f;
    float Y = 0.0f;
    float Z = 0.0f;
    float W = 0.0f;

    constexpr Vector4() noexcept = default;
    constexpr Vector4(float x, float y, float z, float w) noexcept
        : X(x), Y(y), Z(z), W(w) {}
    constexpr Vector4(const Vector3& xyz, float w) noexcept
        : X(xyz.X), Y(xyz.Y), Z(xyz.Z), W(w) {}

    constexpr float& operator[](uint32_t index) noexcept
    {
        return index == 0 ? X : (index == 1 ? Y : (index == 2 ? Z : W));
    }
    constexpr float operator[](uint32_t index) const noexcept
    {
        return index == 0 ? X : (index == 1 ? Y : (index == 2 ? Z : W));
    }

    constexpr Vector4 operator+(const Vector4& rhs) const noexcept
    {
        return { X + rhs.X, Y + rhs.Y, Z + rhs.Z, W + rhs.W };
    }
    constexpr Vector4 operator-(const Vector4& rhs) const noexcept
    {
        return { X - rhs.X, Y - rhs.Y, Z - rhs.Z, W - rhs.W };
    }
    constexpr Vector4 operator*(float scalar) const noexcept
    {
        return { X * scalar, Y * scalar, Z * scalar, W * scalar };
    }

    constexpr float Dot(const Vector4& rhs) const noexcept
    {
        return X * rhs.X + Y * rhs.Y + Z * rhs.Z + W * rhs.W;
    }

    constexpr Vector3 XYZ() const noexcept { return { X, Y, Z }; }

    static constexpr Vector4 Zero() noexcept { return { 0.0f, 0.0f, 0.0f, 0.0f }; }
    static constexpr Vector4 One() noexcept { return { 1.0f, 1.0f, 1.0f, 1.0f }; }
};

} // namespace Aether::Math
