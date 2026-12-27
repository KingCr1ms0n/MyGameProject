#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector3.h"
#include "Core/Math/Vector4.h"

namespace Aether::Animation
{

// A single skeletal joint in rest pose. All matrices use the engine's
// row-major row-vector convention (v' = v * M).
struct Bone
{
    std::string Name;
    int32_t ParentIndex = -1;
    Math::Vector3 RestTranslation{};
    Math::Vector4 RestRotation = { 0.0f, 0.0f, 0.0f, 1.0f }; // xyzw quaternion
    Math::Vector3 RestScale = Math::Vector3::One();
    Math::Matrix4x4 InverseBindPose = Math::Matrix4x4::Identity();
};

// TRS pose of one bone, used as the interpolation domain for animation
// blending (translation + scale lerp, rotation slerp).
struct BoneTransform
{
    Math::Vector3 Translation{};
    Math::Vector4 Rotation = { 0.0f, 0.0f, 0.0f, 1.0f }; // xyzw quaternion
    Math::Vector3 Scale = Math::Vector3::One();

    static BoneTransform FromMatrix(const Math::Matrix4x4& m) noexcept;
    Math::Matrix4x4 ToMatrix() const noexcept;
};

// Quaternion helpers (xyzw, matching glTF / Assimp conventions).
Math::Vector4 QuaternionNormalize(const Math::Vector4& q) noexcept;
Math::Vector4 QuaternionSlerp(const Math::Vector4& a, const Math::Vector4& b, float t) noexcept;

} // namespace Aether::Animation
