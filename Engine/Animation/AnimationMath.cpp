#include "Animation/AnimationMath.h"

#include <algorithm>
#include <cmath>

namespace Aether::Animation
{

Math::Vector4 MultiplyQuaternions(
    const Math::Vector4& a, const Math::Vector4& b) noexcept
{
    return {
        a.W * b.X + a.X * b.W + a.Y * b.Z - a.Z * b.Y,
        a.W * b.Y - a.X * b.Z + a.Y * b.W + a.Z * b.X,
        a.W * b.Z + a.X * b.Y - a.Y * b.X + a.Z * b.W,
        a.W * b.W - a.X * b.X - a.Y * b.Y - a.Z * b.Z
    };
}

Math::Vector4 InverseQuaternion(const Math::Vector4& q) noexcept
{
    const Math::Vector4 normalized = QuaternionNormalize(q);
    return { -normalized.X, -normalized.Y, -normalized.Z, normalized.W };
}

Math::Vector4 QuaternionFromAxisAngle(
    const Math::Vector3& axis, float radians) noexcept
{
    const Math::Vector3 unit = axis.Normalize();
    if (unit.LengthSquared() <= 1e-8f)
    {
        return { 0.0f, 0.0f, 0.0f, 1.0f };
    }
    const float half = radians * 0.5f;
    const float s = std::sin(half);
    return QuaternionNormalize({ unit.X * s, unit.Y * s, unit.Z * s, std::cos(half) });
}

Math::Vector3 RotateVectorByQuaternion(
    const Math::Vector4& q, const Math::Vector3& v) noexcept
{
    const Math::Vector4 normalized = QuaternionNormalize(q);
    const Math::Vector4 qv = MultiplyQuaternions(normalized, { v.X, v.Y, v.Z, 0.0f });
    const Math::Vector4 result = MultiplyQuaternions(qv, InverseQuaternion(normalized));
    return result.XYZ();
}

Math::Vector4 QuaternionBetweenVectors(
    const Math::Vector3& from, const Math::Vector3& to) noexcept
{
    const Math::Vector3 a = from.Normalize();
    const Math::Vector3 b = to.Normalize();
    if (a.LengthSquared() <= 1e-8f || b.LengthSquared() <= 1e-8f)
    {
        return { 0.0f, 0.0f, 0.0f, 1.0f };
    }
    const float dot = std::clamp(a.Dot(b), -1.0f, 1.0f);
    if (dot > 0.999999f)
    {
        return { 0.0f, 0.0f, 0.0f, 1.0f };
    }
    if (dot < -0.999999f)
    {
        Math::Vector3 axis = Math::Vector3::UnitY().Cross(a);
        if (axis.LengthSquared() <= 1e-8f)
        {
            axis = Math::Vector3::UnitX().Cross(a);
        }
        return QuaternionFromAxisAngle(axis, 3.14159265358979323846f);
    }
    const Math::Vector3 axis = a.Cross(b);
    return QuaternionNormalize({ axis.X, axis.Y, axis.Z, 1.0f + dot });
}

float WrapAngleRadians(float radians) noexcept
{
    constexpr float kTwoPi = 6.28318530717958647692f;
    float wrapped = std::fmod(radians, kTwoPi);
    if (wrapped > 3.14159265358979323846f)
    {
        wrapped -= kTwoPi;
    }
    else if (wrapped <= -3.14159265358979323846f)
    {
        wrapped += kTwoPi;
    }
    return wrapped;
}

bool BlendWeightedPose(
    const AnimationPose& from, const AnimationPose& to,
    float alpha, AnimationPose& out) noexcept
{
    return BlendPoses(from, to, alpha, out);
}

} // namespace Aether::Animation
