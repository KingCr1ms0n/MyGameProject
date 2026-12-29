#pragma once

#include <cstdint>
#include <vector>

#include "Animation/AnimationController.h"
#include "Animation/Skeleton.h"
#include "Core/Math/Vector3.h"

namespace Aether::Animation
{

struct TwoBoneIKChain
{
    Math::Vector3 RootPosition{};
    Math::Vector3 JointPosition{};
    Math::Vector3 EndPosition{};
    // World-space point indicating the preferred bend plane / knee direction.
    Math::Vector3 PoleVector{};
    float UpperLength = 0.0f; // <= 0 derives from |JointPosition - RootPosition|
    float LowerLength = 0.0f; // <= 0 derives from |EndPosition - JointPosition|
};

struct TwoBoneIKResult
{
    Math::Vector3 JointPosition{};
    Math::Vector3 EndPosition{};
    float Error = 0.0f;
    bool Reached = false;
    uint32_t Iterations = 0;
};

// Analytical law-of-cosines two-bone IK with optional FABRIK refinement.
// Clamps unreachable targets to the reachable sphere and preserves pole side.
bool SolveTwoBoneIK(
    const TwoBoneIKChain& chain, const Math::Vector3& target,
    TwoBoneIKResult& outResult, uint32_t maxIterations = 8,
    float tolerance = 1e-3f) noexcept;

struct TwoBoneIKPoseConfig
{
    uint32_t UpperBone = 0xFFFFFFFFu;
    uint32_t LowerBone = 0xFFFFFFFFu;
    // Optional; when invalid, the end is placed one lower-bone length past the joint.
    uint32_t EndBone = 0xFFFFFFFFu;
    Math::Vector3 TargetLocal{};
    Math::Vector3 PoleLocal{};
    uint32_t MaxIterations = 8;
    float Tolerance = 1e-3f;
};

// Solves two-bone IK in pose space and writes the resulting local rotations
// for UpperBone and LowerBone back into inOutPose.
bool ApplyTwoBoneIKToPose(
    const Skeleton& skeleton, AnimationPose& inOutPose,
    const TwoBoneIKPoseConfig& config,
    TwoBoneIKResult* outResult = nullptr) noexcept;

} // namespace Aether::Animation
