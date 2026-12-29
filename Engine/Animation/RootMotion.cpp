#include "Animation/RootMotion.h"

#include "Animation/AnimationMath.h"

#include <algorithm>
#include <cmath>

namespace Aether::Animation
{

namespace
{

constexpr float kEpsilon = 1e-6f;

float ExtractYaw(const Math::Vector4& rotation) noexcept
{
    const Math::Vector3 forward = RotateVectorByQuaternion(rotation, Math::Vector3::UnitZ());
    if (forward.LengthSquared() <= kEpsilon)
    {
        return 0.0f;
    }
    return std::atan2(forward.X, forward.Z);
}

} // namespace

bool RootMotionExtractor::Configure(
    const std::string& rootBoneName, const RootMotionFlags& flags, float scale) noexcept
{
    m_rootBoneName = rootBoneName;
    m_flags = flags;
    m_scale = scale;
    return true;
}

RootMotionDelta RootMotionExtractor::ExtractDelta(
    const AnimationPose& previousPose, const AnimationPose& currentPose) const noexcept
{
    return ExtractDeltaImpl(previousPose, currentPose, 0);
}

RootMotionDelta RootMotionExtractor::ExtractDelta(
    const Skeleton& skeleton,
    const AnimationPose& previousPose, const AnimationPose& currentPose) const noexcept
{
    uint32_t index = 0;
    if (!m_rootBoneName.empty())
    {
        const int32_t resolved = skeleton.GetBoneIndex(m_rootBoneName);
        if (resolved < 0)
        {
            return {};
        }
        index = static_cast<uint32_t>(resolved);
    }
    return ExtractDeltaImpl(previousPose, currentPose, index);
}

RootMotionDelta RootMotionExtractor::ExtractDeltaImpl(
    const AnimationPose& previousPose, const AnimationPose& currentPose,
    uint32_t boneIndex) const noexcept
{
    RootMotionDelta delta;
    if (previousPose.Bones.empty() || currentPose.Bones.empty() ||
        previousPose.Bones.size() != currentPose.Bones.size() ||
        boneIndex >= currentPose.Bones.size())
    {
        return delta;
    }
    const BoneTransform& prev = previousPose.Bones[boneIndex];
    const BoneTransform& cur = currentPose.Bones[boneIndex];
    if (m_flags.TranslationX) delta.Translation.X = cur.Translation.X - prev.Translation.X;
    if (m_flags.TranslationY) delta.Translation.Y = cur.Translation.Y - prev.Translation.Y;
    if (m_flags.TranslationZ) delta.Translation.Z = cur.Translation.Z - prev.Translation.Z;
    if (m_flags.RotationY)
    {
        delta.YawRadians = WrapAngleRadians(ExtractYaw(cur.Rotation) - ExtractYaw(prev.Rotation));
    }
    delta.Translation = delta.Translation * m_scale;
    delta.YawRadians *= m_scale;
    return delta;
}

void RootMotionController::Configure(
    const RootMotionFlags& flags, float translationScale, float rotationScale) noexcept
{
    m_flags = flags;
    m_translationScale = translationScale;
    m_rotationScale = rotationScale;
}

void RootMotionController::Reset(const Math::Vector3& position, float yawRadians) noexcept
{
    m_position = position;
    m_yaw = WrapAngleRadians(yawRadians);
    m_elapsed = 0.0f;
    m_totalDelta = RootMotionDelta{};
}

void RootMotionController::ApplyDelta(const RootMotionDelta& delta) noexcept
{
    Math::Vector3 local = delta.Translation;
    if (!m_flags.TranslationX) local.X = 0.0f;
    if (!m_flags.TranslationY) local.Y = 0.0f;
    if (!m_flags.TranslationZ) local.Z = 0.0f;
    local = local * m_translationScale;

    const Math::Vector4 yawRotation = QuaternionFromAxisAngle(Math::Vector3::UnitY(), m_yaw);
    const Math::Vector3 worldDelta = RotateVectorByQuaternion(yawRotation, local);
    m_position = m_position + worldDelta;
    m_totalDelta.Translation = m_totalDelta.Translation + worldDelta;

    if (m_flags.RotationY)
    {
        const float yawStep = WrapAngleRadians(delta.YawRadians * m_rotationScale);
        m_yaw = WrapAngleRadians(m_yaw + yawStep);
        m_totalDelta.YawRadians = WrapAngleRadians(m_totalDelta.YawRadians + yawStep);
    }
}

bool RootMotionController::Update(
    float deltaTime, const AnimationPose& previousPose,
    const AnimationPose& currentPose) noexcept
{
    m_elapsed += std::max(0.0f, deltaTime);
    if (previousPose.Bones.size() != currentPose.Bones.size() || currentPose.Bones.empty())
    {
        return false;
    }
    ApplyDelta(m_extractor.ExtractDelta(previousPose, currentPose));
    return true;
}

bool RootMotionController::Update(
    float deltaTime, const Skeleton& skeleton,
    const AnimationPose& previousPose, const AnimationPose& currentPose) noexcept
{
    m_elapsed += std::max(0.0f, deltaTime);
    if (previousPose.Bones.size() != currentPose.Bones.size() || currentPose.Bones.empty())
    {
        return false;
    }
    ApplyDelta(m_extractor.ExtractDelta(skeleton, previousPose, currentPose));
    return true;
}

Math::Matrix4x4 RootMotionController::GetRootTransform() const noexcept
{
    return Math::Matrix4x4::RotationY(m_yaw) * Math::Matrix4x4::Translation(m_position);
}

} // namespace Aether::Animation
