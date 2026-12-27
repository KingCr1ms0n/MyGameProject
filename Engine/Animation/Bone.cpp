#include "Animation/Bone.h"

#include <algorithm>
#include <cmath>

namespace Aether::Animation
{

Math::Vector4 QuaternionNormalize(const Math::Vector4& q) noexcept
{
    const float length = std::sqrt(q.X * q.X + q.Y * q.Y + q.Z * q.Z + q.W * q.W);
    if (length <= 1e-8f)
    {
        return { 0.0f, 0.0f, 0.0f, 1.0f };
    }
    return q * (1.0f / length);
}

Math::Vector4 QuaternionSlerp(const Math::Vector4& a, const Math::Vector4& b, float t) noexcept
{
    Math::Vector4 q0 = QuaternionNormalize(a);
    Math::Vector4 q1 = QuaternionNormalize(b);
    t = std::clamp(t, 0.0f, 1.0f);

    float dot = q0.X * q1.X + q0.Y * q1.Y + q0.Z * q1.Z + q0.W * q1.W;
    if (dot < 0.0f)
    {
        q1 = { -q1.X, -q1.Y, -q1.Z, -q1.W };
        dot = -dot;
    }
    if (dot > 0.9995f)
    {
        return QuaternionNormalize({
            q0.X + (q1.X - q0.X) * t,
            q0.Y + (q1.Y - q0.Y) * t,
            q0.Z + (q1.Z - q0.Z) * t,
            q0.W + (q1.W - q0.W) * t
        });
    }
    const float theta = std::acos(std::clamp(dot, -1.0f, 1.0f));
    const float sinTheta = std::sin(theta);
    const float w0 = std::sin((1.0f - t) * theta) / sinTheta;
    const float w1 = std::sin(t * theta) / sinTheta;
    return QuaternionNormalize({
        q0.X * w0 + q1.X * w1,
        q0.Y * w0 + q1.Y * w1,
        q0.Z * w0 + q1.Z * w1,
        q0.W * w0 + q1.W * w1
    });
}

Math::Matrix4x4 BoneTransform::ToMatrix() const noexcept
{
    const Math::Vector4 q = QuaternionNormalize(Rotation);
    const float x = q.X, y = q.Y, z = q.Z, w = q.W;
    const float x2 = x + x, y2 = y + y, z2 = z + z;
    const float xx = x * x2, xy = x * y2, xz = x * z2;
    const float yy = y * y2, yz = y * z2, zz = z * z2;
    const float wx = w * x2, wy = w * y2, wz = w * z2;

    // Row-vector (transposed) left-handed rotation matrix; matches
    // Matrix4x4::RotationX/Y/Z in the engine math library.
    return Math::Matrix4x4(std::array<float, 16>{
        (1.0f - (yy + zz)) * Scale.X, (xy + wz) * Scale.X, (xz - wy) * Scale.X, 0.0f,
        (xy - wz) * Scale.Y, (1.0f - (xx + zz)) * Scale.Y, (yz + wx) * Scale.Y, 0.0f,
        (xz + wy) * Scale.Z, (yz - wx) * Scale.Z, (1.0f - (xx + yy)) * Scale.Z, 0.0f,
        Translation.X, Translation.Y, Translation.Z, 1.0f
    });
}

BoneTransform BoneTransform::FromMatrix(const Math::Matrix4x4& m) noexcept
{
    BoneTransform result;
    result.Translation = { m.At(3, 0), m.At(3, 1), m.At(3, 2) };
    const float sx = std::sqrt(m.At(0, 0) * m.At(0, 0) + m.At(0, 1) * m.At(0, 1) +
                               m.At(0, 2) * m.At(0, 2));
    const float sy = std::sqrt(m.At(1, 0) * m.At(1, 0) + m.At(1, 1) * m.At(1, 1) +
                               m.At(1, 2) * m.At(1, 2));
    const float sz = std::sqrt(m.At(2, 0) * m.At(2, 0) + m.At(2, 1) * m.At(2, 1) +
                               m.At(2, 2) * m.At(2, 2));
    result.Scale = { sx, sy, sz };

    const float invX = sx > 1e-8f ? 1.0f / sx : 0.0f;
    const float invY = sy > 1e-8f ? 1.0f / sy : 0.0f;
    const float invZ = sz > 1e-8f ? 1.0f / sz : 0.0f;
    const float m00 = m.At(0, 0) * invX, m01 = m.At(0, 1) * invX, m02 = m.At(0, 2) * invX;
    const float m10 = m.At(1, 0) * invY, m11 = m.At(1, 1) * invY, m12 = m.At(1, 2) * invY;
    const float m20 = m.At(2, 0) * invZ, m21 = m.At(2, 1) * invZ, m22 = m.At(2, 2) * invZ;

    const float trace = m00 + m11 + m22;
    if (trace > 0.0f)
    {
        const float s = std::sqrt(trace + 1.0f) * 2.0f;
        result.Rotation = QuaternionNormalize({
            (m12 - m21) / s, (m20 - m02) / s, (m01 - m10) / s, 0.25f * s
        });
    }
    else if (m00 > m11 && m00 > m22)
    {
        const float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
        result.Rotation = QuaternionNormalize({
            0.25f * s, (m01 + m10) / s, (m02 + m20) / s, (m12 - m21) / s
        });
    }
    else if (m11 > m22)
    {
        const float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
        result.Rotation = QuaternionNormalize({
            (m01 + m10) / s, 0.25f * s, (m12 + m21) / s, (m20 - m02) / s
        });
    }
    else
    {
        const float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
        result.Rotation = QuaternionNormalize({
            (m02 + m20) / s, (m12 + m21) / s, 0.25f * s, (m01 - m10) / s
        });
    }
    return result;
}

} // namespace Aether::Animation
