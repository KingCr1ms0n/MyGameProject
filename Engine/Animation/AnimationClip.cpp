#include "Animation/AnimationClip.h"

#include <algorithm>
#include <cmath>

namespace Aether::Animation
{

namespace
{

template <typename KeyT>
const KeyT* FindSegment(const std::vector<KeyT>& keys, float time, std::size_t& first) noexcept
{
    first = 0;
    if (keys.empty()) return nullptr;
    if (time <= keys.front().Time)
    {
        return &keys.front();
    }
    if (time >= keys.back().Time)
    {
        first = keys.size() - 1;
        return &keys.back();
    }
    const auto it = std::upper_bound(
        keys.begin(), keys.end(), time,
        [](float value, const KeyT& key) { return value < key.Time; });
    const std::size_t hi = static_cast<std::size_t>(it - keys.begin());
    first = hi > 0 ? hi - 1 : 0;
    return nullptr;
}

float SegmentAlpha(float time, float t0, float t1) noexcept
{
    const float span = t1 - t0;
    return span > 1e-7f ? std::clamp((time - t0) / span, 0.0f, 1.0f) : 0.0f;
}

} // namespace

Math::Vector3 AnimationClip::SampleVector(
    const std::vector<VectorKey>& keys, float time, const Math::Vector3& fallback) noexcept
{
    if (keys.empty()) return fallback;
    std::size_t first = 0;
    const VectorKey* boundary = FindSegment(keys, time, first);
    if (boundary) return boundary->Value;
    const VectorKey& a = keys[first];
    const VectorKey& b = keys[first + 1];
    const float alpha = SegmentAlpha(time, a.Time, b.Time);
    return {
        a.Value.X + (b.Value.X - a.Value.X) * alpha,
        a.Value.Y + (b.Value.Y - a.Value.Y) * alpha,
        a.Value.Z + (b.Value.Z - a.Value.Z) * alpha
    };
}

Math::Vector4 AnimationClip::SampleQuaternion(
    const std::vector<QuaternionKey>& keys, float time, const Math::Vector4& fallback) noexcept
{
    if (keys.empty()) return fallback;
    std::size_t first = 0;
    const QuaternionKey* boundary = FindSegment(keys, time, first);
    if (boundary) return QuaternionNormalize(boundary->Value);
    const QuaternionKey& a = keys[first];
    const QuaternionKey& b = keys[first + 1];
    return QuaternionSlerp(a.Value, b.Value, SegmentAlpha(time, a.Time, b.Time));
}

bool AnimationClip::Sample(
    float time, const Skeleton& skeleton,
    std::vector<BoneTransform>& outPose) const noexcept
{
    outPose = skeleton.GetRestPose();
    if (Duration <= 0.0f || outPose.empty())
    {
        return false;
    }
    if (Loop)
    {
        time = std::fmod(time, Duration);
        if (time < 0.0f) time += Duration;
    }
    else
    {
        time = std::clamp(time, 0.0f, Duration);
    }

    for (const AnimationTrack& track : Tracks)
    {
        int32_t boneIndex = track.BoneIndex;
        if (boneIndex < 0 || static_cast<std::size_t>(boneIndex) >= outPose.size())
        {
            boneIndex = skeleton.GetBoneIndex(track.BoneName);
        }
        if (boneIndex < 0 || static_cast<std::size_t>(boneIndex) >= outPose.size())
        {
            continue;
        }
        BoneTransform& bone = outPose[static_cast<std::size_t>(boneIndex)];
        bone.Translation = SampleVector(
            track.Translations, time, bone.Translation);
        bone.Rotation = SampleQuaternion(
            track.Rotations, time, bone.Rotation);
        bone.Scale = SampleVector(track.Scales, time, bone.Scale);
    }
    return true;
}

} // namespace Aether::Animation
