#pragma once

#include <cstdint>
#include <string>

#include "Animation/AnimationController.h"
#include "Animation/Skeleton.h"

namespace Aether::Animation
{

struct RootMotionFlags
{
    bool TranslationX = true;
    bool TranslationY = false;
    bool TranslationZ = true;
    bool RotationY = true;
};

struct RootMotionDelta
{
    Math::Vector3 Translation{};
    float YawRadians = 0.0f;
};

// Computes per-frame root translation and yaw from consecutive root-bone poses.
class RootMotionExtractor
{
public:
    bool Configure(
        const std::string& rootBoneName = {},
        const RootMotionFlags& flags = {},
        float scale = 1.0f) noexcept;

    RootMotionDelta ExtractDelta(
        const AnimationPose& previousPose,
        const AnimationPose& currentPose) const noexcept;

    RootMotionDelta ExtractDelta(
        const Skeleton& skeleton,
        const AnimationPose& previousPose,
        const AnimationPose& currentPose) const noexcept;

    const std::string& GetRootBoneName() const noexcept { return m_rootBoneName; }
    void SetScale(float scale) noexcept { m_scale = scale; }

private:
    RootMotionDelta ExtractDeltaImpl(
        const AnimationPose& previousPose,
        const AnimationPose& currentPose,
        uint32_t boneIndex) const noexcept;

    std::string m_rootBoneName;
    RootMotionFlags m_flags;
    float m_scale = 1.0f;
};

// Integrates extracted root motion into a character world position and yaw.
class RootMotionController
{
public:
    void Configure(
        const RootMotionFlags& flags = {},
        float translationScale = 1.0f,
        float rotationScale = 1.0f) noexcept;

    void SetExtractor(const RootMotionExtractor& extractor) noexcept { m_extractor = extractor; }
    const RootMotionExtractor& GetExtractor() const noexcept { return m_extractor; }

    void Reset(const Math::Vector3& position = {}, float yawRadians = 0.0f) noexcept;
    void ApplyDelta(const RootMotionDelta& delta) noexcept;

    bool Update(
        float deltaTime, const AnimationPose& previousPose,
        const AnimationPose& currentPose) noexcept;

    bool Update(
        float deltaTime, const Skeleton& skeleton,
        const AnimationPose& previousPose,
        const AnimationPose& currentPose) noexcept;

    const Math::Vector3& GetPosition() const noexcept { return m_position; }
    float GetYawRadians() const noexcept { return m_yaw; }
    float GetElapsedTime() const noexcept { return m_elapsed; }
    const RootMotionDelta& GetTotalDelta() const noexcept { return m_totalDelta; }
    Math::Matrix4x4 GetRootTransform() const noexcept;

private:
    RootMotionExtractor m_extractor;
    RootMotionFlags m_flags;
    float m_translationScale = 1.0f;
    float m_rotationScale = 1.0f;
    float m_elapsed = 0.0f;
    Math::Vector3 m_position{};
    float m_yaw = 0.0f;
    RootMotionDelta m_totalDelta{};
};

} // namespace Aether::Animation
