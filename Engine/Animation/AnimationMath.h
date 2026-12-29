#pragma once

#include "Animation/AnimationController.h"
#include "Core/Math/Vector3.h"
#include "Core/Math/Vector4.h"

namespace Aether::Animation
{

// Hamilton product of two xyzw quaternions. For row-vector matrices
// M_row(q) = M_col(q)^T, composing two rotations (apply `first`, then
// `second`) yields MultiplyQuaternions(second, first).
Math::Vector4 MultiplyQuaternions(
    const Math::Vector4& a, const Math::Vector4& b) noexcept;

// Conjugate / inverse of a (normalized) quaternion.
Math::Vector4 InverseQuaternion(const Math::Vector4& q) noexcept;

// Left-handed engine rotation convention: q = (axis * sin(a/2), cos(a/2)).
Math::Vector4 QuaternionFromAxisAngle(
    const Math::Vector3& axis, float radians) noexcept;

// Rotates a 3D vector by q using the same convention as BoneTransform::ToMatrix
// (v' = v * M_row(q), which equals Hamilton q * v * q^-1).
Math::Vector3 RotateVectorByQuaternion(
    const Math::Vector4& q, const Math::Vector3& v) noexcept;

// Returns the shortest-arc rotation mapping normalized `from` onto `to`.
Math::Vector4 QuaternionBetweenVectors(
    const Math::Vector3& from, const Math::Vector3& to) noexcept;

// Wraps radians to (-pi, pi].
float WrapAngleRadians(float radians) noexcept;

// Merges two normalized poses by [0,1] weight using translation/scale lerp
// and shortest-arc rotation slerp. Mismatched bone counts return false.
bool BlendWeightedPose(
    const AnimationPose& from, const AnimationPose& to,
    float alpha, AnimationPose& out) noexcept;

} // namespace Aether::Animation
