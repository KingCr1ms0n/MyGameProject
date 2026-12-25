#pragma once

#include "Core/Math/MathUtils.h"

namespace Aether::Math
{

struct Vector3
{
    float X = 0.0f;
    float Y = 0.0f;
    float Z = 0.0f;

    constexpr Vector3() noexcept = default;
    constexpr Vector3(float x, float y, float z) noexcept : X(x), Y(y), Z(z) {}

    constexpr float& operator[](uint32_t index) noexcept
    {
        return index == 0 ? X : (index == 1 ? Y : Z);
    }
    constexpr float operator[](uint32_t index) const noexcept
    {
        return index == 0 ? X : (index == 1 ? Y : Z);
    }

    constexpr Vector3 operator+(const Vector3& rhs) const noexcept { return { X + rhs.X, Y + rhs.Y, Z + rhs.Z }; }
    constexpr Vector3 operator-(const Vector3& rhs) const noexcept { return { X - rhs.X, Y - rhs.Y, Z - rhs.Z }; }
    constexpr Vector3 operator-() const noexcept { return { -X, -Y, -Z }; }
    constexpr Vector3 operator*(float scalar) const noexcept { return { X * scalar, Y * scalar, Z * scalar }; }
    constexpr Vector3 operator/(float scalar) const noexcept { return { X / scalar, Y / scalar, Z / scalar }; }

    constexpr Vector3& operator+=(const Vector3& rhs) noexcept { X += rhs.X; Y += rhs.Y; Z += rhs.Z; return *this; }
    constexpr Vector3& operator-=(const Vector3& rhs) noexcept { X -= rhs.X; Y -= rhs.Y; Z -= rhs.Z; return *this; }
    constexpr Vector3& operator*=(float scalar) noexcept { X *= scalar; Y *= scalar; Z *= scalar; return *this; }

    constexpr float Dot(const Vector3& rhs) const noexcept
    {
        return X * rhs.X + Y * rhs.Y + Z * rhs.Z;
    }

    // Standard right-handed cross product formula (coordinate handedness is
    // determined by how the basis is interpreted by the matrix helpers).
    constexpr Vector3 Cross(const Vector3& rhs) const noexcept
    {
        return {
            Y * rhs.Z - Z * rhs.Y,
            Z * rhs.X - X * rhs.Z,
            X * rhs.Y - Y * rhs.X
        };
    }

    inline float LengthSquared() const noexcept { return Dot(*this); }
    inline float Length() const noexcept { return std::sqrt(LengthSquared()); }

    inline Vector3 Normalize() const noexcept
    {
        const float length = Length();
        return length > 1e-6f ? (*this / length) : Vector3{};
    }

    constexpr Vector3 Lerp(const Vector3& rhs, float t) const noexcept
    {
        return {
            Math::Lerp(X, rhs.X, t),
            Math::Lerp(Y, rhs.Y, t),
            Math::Lerp(Z, rhs.Z, t)
        };
    }

    static constexpr Vector3 Zero() noexcept { return { 0.0f, 0.0f, 0.0f }; }
    static constexpr Vector3 One() noexcept { return { 1.0f, 1.0f, 1.0f }; }
    static constexpr Vector3 UnitX() noexcept { return { 1.0f, 0.0f, 0.0f }; }
    static constexpr Vector3 UnitY() noexcept { return { 0.0f, 1.0f, 0.0f }; }
    static constexpr Vector3 UnitZ() noexcept { return { 0.0f, 0.0f, 1.0f }; }
};

} // namespace Aether::Math
