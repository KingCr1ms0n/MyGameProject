#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "Animation/AnimationClip.h"
#include "Animation/AnimationStateMachine.h"
#include "Animation/Skeleton.h"
#include "Demo001/Source/Game/CharacterAnimationRig.h"
#include "Gameplay/Character/CharacterTypes.h"

namespace
{

using namespace Aether;
using namespace Aether::Demo001;
using State = CharacterAnimationRig::LocomotionState;

std::shared_ptr<const Animation::AnimationClip> MakeClip(
    const std::string& name, float duration)
{
    auto clip = std::make_shared<Animation::AnimationClip>();
    clip->Name = name;
    clip->Duration = duration;
    clip->Loop = true;
    Animation::AnimationTrack track;
    track.BoneName = "Hips";
    const float angle = name == "Jump" ? 0.5f : 0.15f;
    track.Rotations.push_back({ 0.0f, { 0.0f, 0.0f, 0.0f, 1.0f } });
    track.Rotations.push_back({ duration * 0.5f, { 0.0f, angle, 0.0f,
        std::sqrt(1.0f - angle * angle) } });
    track.Rotations.push_back({ duration, { 0.0f, 0.0f, 0.0f, 1.0f } });
    clip->Tracks.push_back(std::move(track));
    return clip;
}

std::vector<std::shared_ptr<const Animation::AnimationClip>> MakeCharacterClips()
{
    return {
        MakeClip("Idle", 2.0f),
        MakeClip("Walk", 1.0f),
        MakeClip("Run", 0.64f),
        MakeClip("Jump", 0.9f)
    };
}

Animation::Skeleton MakeSkeleton()
{
    Animation::Bone bone;
    bone.Name = "Hips";
    Animation::Skeleton skeleton;
    EXPECT_TRUE(skeleton.Initialize({ bone }));
    return skeleton;
}

Gameplay::CharacterSnapshot MakeSnapshot(
    float speedX, float velocityY = 0.0f, bool grounded = true)
{
    Gameplay::CharacterSnapshot snapshot;
    snapshot.Velocity = { speedX, velocityY, 0.0f };
    snapshot.Grounded = grounded;
    return snapshot;
}

void Advance(CharacterAnimationRig& rig, const Animation::Skeleton& skeleton,
    const Gameplay::CharacterSnapshot& snapshot, float duration, float step = 1.0f / 60.0f)
{
    float elapsed = 0.0f;
    while (elapsed < duration - 1.0e-5f)
    {
        const float dt = std::min(step, duration - elapsed);
        rig.Update(dt, snapshot);
        Animation::AnimationPose pose;
        EXPECT_TRUE(rig.Tick(dt, skeleton, pose));
        EXPECT_EQ(pose.Bones.size(), skeleton.GetBoneCount());
        elapsed += dt;
    }
}

TEST(Demo001AnimationTests, RigBuildsSixStatesAndStartsInIdle)
{
    CharacterAnimationRig rig(MakeCharacterClips());
    ASSERT_TRUE(rig.IsValid());
    const auto machine = rig.GetStateMachine();
    ASSERT_NE(machine, nullptr);
    EXPECT_EQ(machine->GetStateCount(), 6u);
    EXPECT_EQ(machine->GetTransitionCount(), 20u);
    EXPECT_EQ(rig.GetState(), State::Idle);
    EXPECT_STREQ(rig.GetStateName(), "Idle");
    EXPECT_FLOAT_EQ(rig.GetPlaybackRate(), 1.0f);

    const auto* jump = machine->GetState(static_cast<uint32_t>(State::Jump));
    const auto* fall = machine->GetState(static_cast<uint32_t>(State::Fall));
    const auto* land = machine->GetState(static_cast<uint32_t>(State::Land));
    ASSERT_NE(jump, nullptr);
    ASSERT_NE(fall, nullptr);
    ASSERT_NE(land, nullptr);
    EXPECT_FALSE(jump->Loop);
    EXPECT_FALSE(fall->Loop);
    EXPECT_FALSE(land->Loop);
    EXPECT_FLOAT_EQ(fall->Speed, 0.35f);
}

TEST(Demo001AnimationTests, IdleWalkRunIdleCrossFadesAndMatchesCadence)
{
    CharacterAnimationRig rig(MakeCharacterClips());
    const Animation::Skeleton skeleton = MakeSkeleton();
    ASSERT_TRUE(rig.IsValid());

    Advance(rig, skeleton, MakeSnapshot(2.0f), 0.05f);
    EXPECT_EQ(rig.GetState(), State::Walk);
    EXPECT_TRUE(rig.GetStateMachine()->IsBlending());
    EXPECT_NEAR(rig.GetPlaybackRate(), 2.0f / CharacterAnimationRig::kWalkNominalSpeed, 1.0e-5f);

    Advance(rig, skeleton, MakeSnapshot(2.0f), 0.30f);
    EXPECT_FALSE(rig.GetStateMachine()->IsBlending());

    Advance(rig, skeleton, MakeSnapshot(7.0f), 0.05f);
    EXPECT_EQ(rig.GetState(), State::Run);
    EXPECT_NEAR(rig.GetPlaybackRate(), 7.0f / CharacterAnimationRig::kRunNominalSpeed, 1.0e-5f);

    Advance(rig, skeleton, MakeSnapshot(7.0f), 0.30f);
    EXPECT_FALSE(rig.GetStateMachine()->IsBlending());

    Advance(rig, skeleton, MakeSnapshot(0.0f), 0.05f);
    EXPECT_EQ(rig.GetState(), State::Idle);
    EXPECT_FLOAT_EQ(rig.GetPlaybackRate(), 1.0f);
    EXPECT_FLOAT_EQ(rig.GetLocomotionLevel(), 0.0f);
}

TEST(Demo001AnimationTests, JumpFallLandSequenceReturnsToGroundedLocomotion)
{
    CharacterAnimationRig rig(MakeCharacterClips());
    const Animation::Skeleton skeleton = MakeSkeleton();
    ASSERT_TRUE(rig.IsValid());

    Advance(rig, skeleton, MakeSnapshot(3.5f, 5.0f, false), 0.05f);
    EXPECT_EQ(rig.GetState(), State::Jump);
    EXPECT_TRUE(rig.GetStateMachine()->IsBlending());

    Advance(rig, skeleton, MakeSnapshot(3.5f, -2.0f, false), 0.20f);
    EXPECT_EQ(rig.GetState(), State::Fall);

    Advance(rig, skeleton, MakeSnapshot(3.5f, -1.0f, true), 0.05f);
    EXPECT_EQ(rig.GetState(), State::Land);
    EXPECT_TRUE(rig.GetStateMachine()->IsBlending());

    Advance(rig, skeleton, MakeSnapshot(3.5f, 0.0f, true), 0.60f);
    EXPECT_EQ(rig.GetState(), State::Walk);
    EXPECT_FALSE(rig.GetStateMachine()->IsBlending());
}

TEST(Demo001AnimationTests, RapidTransitionsNeverLeaveStateMachineStuck)
{
    CharacterAnimationRig rig(MakeCharacterClips());
    const Animation::Skeleton skeleton = MakeSkeleton();
    ASSERT_TRUE(rig.IsValid());

    for (int i = 0; i < 12; ++i)
    {
        const bool airborne = (i % 3 == 0);
        const float speed = (i % 2 == 0) ? 7.0f : 0.0f;
        const float vy = airborne ? ((i % 2 == 0) ? 4.0f : -1.0f) : 0.0f;
        Advance(rig, skeleton, MakeSnapshot(speed, vy, !airborne), 0.04f);
        EXPECT_NE(rig.GetStateMachine()->GetCurrentStateId(),
            Animation::AnimationStateMachine::kInvalidState);
    }
    Advance(rig, skeleton, MakeSnapshot(0.0f, 0.0f, true), 0.60f);
    EXPECT_EQ(rig.GetState(), State::Idle);
}

TEST(Demo001AnimationTests, RejectsMissingOrInvalidClips)
{
    CharacterAnimationRig empty({});
    EXPECT_FALSE(empty.IsValid());
    EXPECT_STREQ(empty.GetStateName(), "None");

    auto clips = MakeCharacterClips();
    clips[2] = nullptr;
    CharacterAnimationRig broken(std::move(clips));
    EXPECT_FALSE(broken.IsValid());
}

} // namespace
