#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "Animation/Bone.h"
#include "Animation/Skeleton.h"
#include "Core/Math/Vector3.h"
#include "Core/Math/Vector4.h"

namespace Aether::Animation
{

struct VectorKey
{
    float Time = 0.0f;
    Math::Vector3 Value{};
};

struct QuaternionKey
{
    float Time = 0.0f;
    Math::Vector4 Value = { 0.0f, 0.0f, 0.0f, 1.0f };
};

// Per-bone animation curves. BoneName is authoritative for glTF imports;
// BoneIndex is an optional fast path for procedurally constructed clips.
struct AnimationTrack
{
    std::string BoneName;
    int32_t BoneIndex = -1;
    std::vector<VectorKey> Translations;
    std::vector<QuaternionKey> Rotations;
    std::vector<VectorKey> Scales;
};

// Time-ordered skeletal animation curves sampled into a local TRS pose.
class AnimationClip
{
public:
    std::string Name;
    float Duration = 0.0f;
    float TicksPerSecond = 1.0f;
    bool Loop = true;
    std::vector<AnimationTrack> Tracks;

    float GetDuration() const noexcept { return Duration; }
    bool IsValid() const noexcept { return Duration > 0.0f && !Tracks.empty(); }

    // Populates one local BoneTransform per skeleton bone. Tracks without
    // keys fall back to the skeleton rest pose.
    bool Sample(
        float time, const Skeleton& skeleton,
        std::vector<BoneTransform>& outPose) const noexcept;

    static Math::Vector3 SampleVector(
        const std::vector<VectorKey>& keys, float time, const Math::Vector3& fallback) noexcept;
    static Math::Vector4 SampleQuaternion(
        const std::vector<QuaternionKey>& keys, float time,
        const Math::Vector4& fallback) noexcept;
};

} // namespace Aether::Animation
