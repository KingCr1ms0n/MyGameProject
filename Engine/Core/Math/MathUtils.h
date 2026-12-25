#pragma once

#include <cmath>
#include <cstdint>

namespace Aether::Math
{

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kHalfPi = 1.57079632679489661923f;

constexpr float DegreesToRadians(float degrees) noexcept
{
    return degrees * (kPi / 180.0f);
}

constexpr float RadiansToDegrees(float radians) noexcept
{
    return radians * (180.0f / kPi);
}

constexpr float Clamp(float value, float minValue, float maxValue) noexcept
{
    return value < minValue ? minValue : (value > maxValue ? maxValue : value);
}

constexpr float Lerp(float a, float b, float t) noexcept
{
    return a + (b - a) * t;
}

inline bool IsNearlyEqual(float a, float b, float epsilon = 1e-5f) noexcept
{
    return std::fabs(a - b) <= epsilon;
}

// Row-major convention used throughout the engine:
//   - Left-handed coordinate system (X right, Y up, Z forward)
//   - Row vectors: transformed = v * M, composition = A * B (apply A, then B)
//   - DirectXMath / HLSL `row_major` cbuffer layout
inline constexpr uint32_t kMatrixDimension = 4;

} // namespace Aether::Math
