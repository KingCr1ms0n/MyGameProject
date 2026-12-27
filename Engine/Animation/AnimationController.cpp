#include "Animation/AnimationController.h"

#include <algorithm>
#include <cmath>

namespace Aether::Animation
{

bool BlendPoses(
    const AnimationPose& from, const AnimationPose& to,
    float alpha, AnimationPose& out) noexcept
{
    const std::size_t count = to.Bones.size();
    if (from.Bones.size() != count)
    {
        return false;
    }
    alpha = std::clamp(alpha, 0.0f, 1.0f);
    out.Bones.resize(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        const BoneTransform& a = from.Bones[i];
        const BoneTransform& b = to.Bones[i];
        BoneTransform& result = out.Bones[i];
        result.Translation = {
            a.Translation.X + (b.Translation.X - a.Translation.X) * alpha,
            a.Translation.Y + (b.Translation.Y - a.Translation.Y) * alpha,
            a.Translation.Z + (b.Translation.Z - a.Translation.Z) * alpha
        };
        result.Rotation = QuaternionSlerp(a.Rotation, b.Rotation, alpha);
        result.Scale = {
            a.Scale.X + (b.Scale.X - a.Scale.X) * alpha,
            a.Scale.Y + (b.Scale.Y - a.Scale.Y) * alpha,
            a.Scale.Z + (b.Scale.Z - a.Scale.Z) * alpha
        };
    }
    return true;
}

void AnimationController::SetClips(
    std::vector<std::shared_ptr<const AnimationClip>> clips)
{
    m_clips = std::move(clips);
    m_active = 0;
    m_previous = 0;
    m_time = 0.0f;
    m_previousTime = 0.0f;
    m_fadeDuration = 0.0f;
    m_fadeElapsed = 0.0f;
    m_blendAlpha = 1.0f;
}

std::shared_ptr<const AnimationClip> AnimationController::GetClip(uint32_t index) const noexcept
{
    return index < m_clips.size() ? m_clips[index] : nullptr;
}

bool AnimationController::Play(uint32_t clipIndex, float fadeDuration)
{
    if (clipIndex >= m_clips.size() || !m_clips[clipIndex])
    {
        return false;
    }
    const float alpha = m_fadeDuration > 0.0f ? m_blendAlpha : 1.0f;
    if (!(fadeDuration > 0.0f && m_clips[m_active] && alpha < 1.0f))
    {
        m_previous = m_active;
        m_previousTime = m_time;
    }
    m_active = clipIndex;
    m_time = 0.0f;
    m_fadeDuration = fadeDuration;
    m_fadeElapsed = 0.0f;
    m_blendAlpha = fadeDuration > 0.0f ? 0.0f : 1.0f;
    m_playing = true;
    return true;
}

void AnimationController::Stop()
{
    m_playing = false;
    m_time = 0.0f;
    m_previousTime = 0.0f;
    m_fadeDuration = 0.0f;
    m_fadeElapsed = 0.0f;
    m_blendAlpha = 1.0f;
}

bool AnimationController::Update(
    float deltaTime, const Skeleton& skeleton, AnimationPose& outPose,
    std::vector<Math::Matrix4x4>* outSkinningMatrices)
{
    const std::shared_ptr<const AnimationClip> active =
        m_active < m_clips.size() ? m_clips[m_active] : nullptr;
    if (!active || skeleton.GetBoneCount() == 0)
    {
        return false;
    }
    if (m_playing)
    {
        const float step = deltaTime * m_speed;
        m_time += step;
        m_previousTime += step;
        if (m_fadeDuration > 0.0f)
        {
            m_fadeElapsed += deltaTime;
            m_blendAlpha = std::clamp(m_fadeElapsed / m_fadeDuration, 0.0f, 1.0f);
        }
    }

    AnimationPose targetPose;
    if (!active->Sample(m_time, skeleton, targetPose.Bones))
    {
        return false;
    }
    const std::shared_ptr<const AnimationClip> previous =
        m_previous < m_clips.size() ? m_clips[m_previous] : nullptr;
    if (m_fadeDuration > 0.0f && m_blendAlpha < 1.0f && previous && m_previous != m_active)
    {
        AnimationPose sourcePose;
        previous->Sample(m_previousTime, skeleton, sourcePose.Bones);
        if (!BlendPoses(sourcePose, targetPose, m_blendAlpha, outPose))
        {
            outPose = targetPose;
        }
    }
    else
    {
        outPose = targetPose;
    }
    if (outSkinningMatrices)
    {
        return skeleton.ComputeSkinningMatrices(outPose.Bones, *outSkinningMatrices);
    }
    return true;
}

} // namespace Aether::Animation
