#include "Animation/InverseKinematics.h"

#include "Animation/AnimationMath.h"

#include <algorithm>
#include <cmath>

namespace Aether::Animation
{

namespace
{

constexpr float kEpsilon = 1e-6f;
constexpr uint32_t kInvalidBone = 0xFFFFFFFFu;

Math::Vector3 PerpendicularAxis(const Math::Vector3& direction) noexcept
{
    Math::Vector3 candidate = Math::Vector3::UnitY().Cross(direction);
    if (candidate.LengthSquared() <= kEpsilon)
    {
        candidate = Math::Vector3::UnitX().Cross(direction);
    }
    if (candidate.LengthSquared() <= kEpsilon)
    {
        candidate = Math::Vector3::UnitZ().Cross(direction);
    }
    return candidate.Normalize();
}

Math::Vector4 GlobalRotation(const Math::Matrix4x4& global) noexcept
{
    return BoneTransform::FromMatrix(global).Rotation;
}

} // namespace

bool SolveTwoBoneIK(
    const TwoBoneIKChain& chain, const Math::Vector3& target,
    TwoBoneIKResult& outResult, uint32_t maxIterations,
    float tolerance) noexcept
{
    const float l1 = chain.UpperLength > 0.0f
        ? chain.UpperLength
        : (chain.JointPosition - chain.RootPosition).Length();
    const float l2 = chain.LowerLength > 0.0f
        ? chain.LowerLength
        : (chain.EndPosition - chain.JointPosition).Length();
    if (l1 <= kEpsilon || l2 <= kEpsilon)
    {
        return false;
    }

    const Math::Vector3 root = chain.RootPosition;
    Math::Vector3 toTarget = target - root;
    float distance = toTarget.Length();
    if (distance <= kEpsilon)
    {
        toTarget = chain.EndPosition - root;
        if (toTarget.LengthSquared() <= kEpsilon)
        {
            toTarget = Math::Vector3::UnitY();
        }
        distance = toTarget.Length();
    }
    const Math::Vector3 direction = toTarget / distance;

    const float maxReach = l1 + l2 - kEpsilon;
    const float minReach = std::fabs(l1 - l2) + kEpsilon;
    const float clampedDistance = std::clamp(distance, minReach, maxReach);

    // Pole hint projected onto the plane perpendicular to root->target.
    Math::Vector3 poleDir = chain.PoleVector - root;
    poleDir = poleDir - direction * poleDir.Dot(direction);
    if (poleDir.LengthSquared() <= kEpsilon)
    {
        poleDir = PerpendicularAxis(direction);
    }
    else
    {
        poleDir = poleDir.Normalize();
    }

    const float along = (l1 * l1 - l2 * l2 + clampedDistance * clampedDistance) /
                        (2.0f * clampedDistance);
    const float height = std::sqrt(std::max(l1 * l1 - along * along, 0.0f));
    Math::Vector3 joint = root + direction * along + poleDir * height;
    Math::Vector3 end = root + direction * clampedDistance;

    outResult.Iterations = 1;
    outResult.Error = (end - target).Length();
    outResult.Reached = outResult.Error <= tolerance;

    // Refine with FABRIK when lengths are inconsistent or the target is
    // unreachable; keep the analytical result if it is already better.
    if (!outResult.Reached && maxIterations > 0)
    {
        Math::Vector3 fJoint = joint;
        Math::Vector3 fEnd = end;
        float bestError = outResult.Error;
        for (uint32_t iteration = 0; iteration < maxIterations; ++iteration)
        {
            const Math::Vector3 backwardDir = (fJoint - target).Normalize();
            fJoint = target + backwardDir * l2;
            const Math::Vector3 forwardDir = (fJoint - root).Normalize();
            fJoint = root + forwardDir * l1;
            fEnd = fJoint + (target - fJoint).Normalize() * l2;

            const float error = (fEnd - target).Length();
            ++outResult.Iterations;
            if (error < bestError &&
                (fJoint - root).Dot(poleDir) >= -kEpsilon)
            {
                bestError = error;
                joint = fJoint;
                end = fEnd;
            }
            if (error <= tolerance)
            {
                break;
            }
        }
        outResult.Error = bestError;
    }

    outResult.JointPosition = joint;
    outResult.EndPosition = end;
    outResult.Reached = outResult.Error <= tolerance;
    return true;
}

bool ApplyTwoBoneIKToPose(
    const Skeleton& skeleton, AnimationPose& inOutPose,
    const TwoBoneIKPoseConfig& config,
    TwoBoneIKResult* outResult) noexcept
{
    const std::size_t count = skeleton.GetBoneCount();
    if (config.UpperBone == kInvalidBone || config.LowerBone == kInvalidBone ||
        config.UpperBone >= count || config.LowerBone >= count ||
        inOutPose.Bones.size() != count)
    {
        return false;
    }
    if (config.EndBone != kInvalidBone && config.EndBone >= count)
    {
        return false;
    }

    std::vector<Math::Matrix4x4> globals;
    if (!skeleton.ComputeGlobalMatrices(inOutPose.Bones, globals))
    {
        return false;
    }
    const Math::Vector3 root = globals[config.UpperBone].TransformPoint({ 0.0f, 0.0f, 0.0f });
    const Math::Vector3 joint = globals[config.LowerBone].TransformPoint({ 0.0f, 0.0f, 0.0f });
    Math::Vector3 end = joint + (joint - root);
    if (config.EndBone != kInvalidBone)
    {
        end = globals[config.EndBone].TransformPoint({ 0.0f, 0.0f, 0.0f });
    }

    TwoBoneIKChain chain;
    chain.RootPosition = root;
    chain.JointPosition = joint;
    chain.EndPosition = end;
    chain.PoleVector = config.PoleLocal;
    chain.UpperLength = (joint - root).Length();
    chain.LowerLength = (end - joint).Length();
    if (chain.UpperLength <= kEpsilon || chain.LowerLength <= kEpsilon)
    {
        return false;
    }

    TwoBoneIKResult solved;
    if (!SolveTwoBoneIK(chain, config.TargetLocal, solved,
            config.MaxIterations, config.Tolerance))
    {
        return false;
    }

    // Rotate the upper bone in its parent's frame so its child direction
    // aligns with root -> solvedJoint.
    const int32_t upperParentIndex =
        skeleton.GetBone(static_cast<uint32_t>(config.UpperBone)).ParentIndex;
    const Math::Vector4 upperParentWorldRot = upperParentIndex >= 0
        ? GlobalRotation(globals[static_cast<uint32_t>(upperParentIndex)])
        : Math::Vector4{ 0.0f, 0.0f, 0.0f, 1.0f };

    const Math::Vector4 upperDeltaWorld = QuaternionBetweenVectors(
        joint - root, solved.JointPosition - root);
    const Math::Vector4 upperDeltaLocal = MultiplyQuaternions(
        InverseQuaternion(upperParentWorldRot),
        MultiplyQuaternions(upperDeltaWorld, upperParentWorldRot));
    inOutPose.Bones[config.UpperBone].Rotation = QuaternionNormalize(
        MultiplyQuaternions(upperDeltaLocal, inOutPose.Bones[config.UpperBone].Rotation));

    if (!skeleton.ComputeGlobalMatrices(inOutPose.Bones, globals))
    {
        return false;
    }

    const Math::Vector3 newJoint =
        globals[config.LowerBone].TransformPoint({ 0.0f, 0.0f, 0.0f });
    const Math::Vector3 newEnd = config.EndBone != kInvalidBone
        ? globals[config.EndBone].TransformPoint({ 0.0f, 0.0f, 0.0f })
        : newJoint + (newJoint - root);
    const Math::Vector4 lowerParentWorldRot = GlobalRotation(globals[config.UpperBone]);
    const Math::Vector4 lowerDeltaWorld = QuaternionBetweenVectors(
        newEnd - newJoint, solved.EndPosition - solved.JointPosition);
    const Math::Vector4 lowerDeltaLocal = MultiplyQuaternions(
        InverseQuaternion(lowerParentWorldRot),
        MultiplyQuaternions(lowerDeltaWorld, lowerParentWorldRot));
    inOutPose.Bones[config.LowerBone].Rotation = QuaternionNormalize(
        MultiplyQuaternions(lowerDeltaLocal, inOutPose.Bones[config.LowerBone].Rotation));

    if (outResult)
    {
        *outResult = solved;
        if (skeleton.ComputeGlobalMatrices(inOutPose.Bones, globals))
        {
            const Math::Vector3 finalEnd = config.EndBone != kInvalidBone
                ? globals[config.EndBone].TransformPoint({ 0.0f, 0.0f, 0.0f })
                : globals[config.LowerBone].TransformPoint({ 0.0f, 0.0f, 0.0f }) +
                  (globals[config.LowerBone].TransformPoint({ 0.0f, 0.0f, 0.0f }) - root);
            outResult->EndPosition = finalEnd;
            outResult->Error = (finalEnd - config.TargetLocal).Length();
            outResult->Reached = outResult->Error <= config.Tolerance;
        }
    }
    return true;
}

} // namespace Aether::Animation
