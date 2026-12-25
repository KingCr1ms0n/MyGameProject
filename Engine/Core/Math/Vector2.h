#pragma once

#include "Core/Math/MathUtils.h"

namespace Aether::Math
{

struct Vector2
{
    float X = 0.0f;
    float Y = 0.0f;

    constexpr Vector2() noexcept = default;
    constexpr Vector2(float x, float y) noexcept : X(x), Y(y) {}

    constexpr Vector2 operator+(const Vector2& rhs) const noexcept { return { X + rhs.X, Y + rhs.Y }; }
    constexpr Vector2 operator-(const Vector2& rhs) const noexcept { return { X - rhs.X, Y - rhs.Y }; }
    constexpr Vector2 operator*(float scalar) const noexcept { return { X * scalar, Y * scalar }; }
    constexpr Vector2 operator/(float scalar) const noexcept { return { X / scalar, Y / scalar }; }

    constexpr Vector2& operator+=(const Vector2& rhs) noexcept { X += rhs.X; Y += rhs.Y; return *this; }
    constexpr Vector2& operator-=(const Vector2& rhs) noexcept { X -= rhs.X; Y -= rhs.Y; return *this; }
    constexpr Vector2& operator*=(float scalar) noexcept { X *= scalar; Y *= scalar; return *this; }

    constexpr float Dot(const Vector2& rhs) const noexcept { return X * rhs.X + Y * rhs.Y; }
    inline float Length() const noexcept { return std::sqrt(Dot(*this)); }
    inline Vector2 Normalize() const noexcept
    {
        const float length = Length();
        return length > 1e-6f ? (*this / length) : Vector2{};
    }

    static constexpr Vector2 Zero() noexcept { return { 0.0f, 0.0f }; }
    static constexpr Vector2 One() noexcept { return { 1.0f, 1.0f }; }
};

} // namespace Aether::Math
