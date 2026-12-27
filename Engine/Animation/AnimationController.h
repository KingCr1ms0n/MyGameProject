#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "Animation/AnimationClip.h"
#include "Animation/Skeleton.h"
#include "Core/Math/Matrix4x4.h"

namespace Aether::Animation
{

struct AnimationPose
{
    std::vector<BoneTransform> Bones;
};

// Linear translation/scale + shortest-arc quaternion slerp blending between
// two fully sampled local poses.
bool BlendPoses(
    const AnimationPose& from, const AnimationPose& to,
    float alpha, AnimationPose& out) noexcept;

// Plays clips from a set, advances time, drives cross-fade blending, and
// optionally produces the final skinning matrices for a Skeleton.
class AnimationController
{
public:
    void SetClips(std::vector<std::shared_ptr<const AnimationClip>> clips);
    std::size_t GetClipCount() const noexcept { return m_clips.size(); }
    std::shared_ptr<const AnimationClip> GetClip(uint32_t index) const noexcept;

    bool Play(uint32_t clipIndex, float fadeDuration = 0.0f);
    void Pause() noexcept { m_playing = false; }
    void Resume() noexcept { m_playing = true; }
    void Stop();

    void SetPlaybackSpeed(float speed) noexcept { m_speed = speed; }
    float GetPlaybackSpeed() const noexcept { return m_speed; }
    void SetLoop(bool loop) noexcept { m_loop = loop; }
    bool IsLooping() const noexcept { return m_loop; }
    void SetTime(float time) noexcept { m_time = time; }
    float GetTime() const noexcept { return m_time; }
    bool IsPlaying() const noexcept { return m_playing; }
    uint32_t GetActiveClipIndex() const noexcept { return m_active; }
    uint32_t GetPreviousClipIndex() const noexcept { return m_previous; }
    float GetBlendAlpha() const noexcept { return m_blendAlpha; }
    bool IsBlending() const noexcept { return m_fadeDuration > 0.0f && m_blendAlpha < 1.0f; }

    // Advances playback by deltaTime and evaluates the blended local pose.
    // If outSkinningMatrices is non-null, computes skinning matrices too.
    bool Update(
        float deltaTime, const Skeleton& skeleton, AnimationPose& outPose,
        std::vector<Math::Matrix4x4>* outSkinningMatrices = nullptr);

private:
    std::vector<std::shared_ptr<const AnimationClip>> m_clips;
    uint32_t m_active = 0;
    uint32_t m_previous = 0;
    float m_time = 0.0f;
    float m_previousTime = 0.0f;
    float m_speed = 1.0f;
    float m_fadeDuration = 0.0f;
    float m_fadeElapsed = 0.0f;
    float m_blendAlpha = 1.0f;
    bool m_loop = true;
    bool m_playing = true;
};

} // namespace Aether::Animation
