#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "Animation/AnimationClip.h"
#include "Animation/AnimationLayer.h"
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
    const float angle = name == "Jump" ? 0.5f : 0.15f;
    for (const char* boneName : { "Hips", "Spine", "Chest", "Head",
                                  "RightUpperArm", "LeftUpperArm" })
    {
        Animation::AnimationTrack track;
        track.BoneName = boneName;
        track.Rotations.push_back({ 0.0f, { 0.0f, 0.0f, 0.0f, 1.0f } });
        track.Rotations.push_back({ duration * 0.5f, { 0.0f, angle, 0.0f,
            std::sqrt(1.0f - angle * angle) } });
        track.Rotations.push_back({ duration, { 0.0f, 0.0f, 0.0f, 1.0f } });
        clip->Tracks.push_back(std::move(track));
    }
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

std::vector<std::shared_ptr<const Animation::AnimationClip>> MakeExtendedClips()
{
    auto clips = MakeCharacterClips();
    clips.push_back(MakeClip("TurnLeft", 0.45f));
    clips.push_back(MakeClip("TurnRight", 0.45f));
    clips.push_back(MakeClip("Stop", 0.30f));
    clips.push_back(MakeClip("Swim", 1.10f));
    clips.push_back(MakeClip("Interact", 0.55f));
    clips.push_back(MakeClip("Hit", 0.35f));
    return clips;
}

Animation::Skeleton MakeSkeleton()
{
    struct BoneSpec { const char* Name; int32_t Parent; };
    constexpr BoneSpec specs[] = {
        { "Root", -1 }, { "Hips", 0 }, { "Spine", 1 }, { "Chest", 2 },
        { "Head", 3 }, { "LeftUpperArm", 3 }, { "LeftForearm", 5 },
        { "RightUpperArm", 3 }, { "RightForearm", 7 },
        { "LeftThigh", 1 }, { "LeftShin", 9 },
        { "RightThigh", 1 }, { "RightShin", 11 }
    };
    std::vector<Animation::Bone> bones;
    for (const auto& spec : specs)
    {
        Animation::Bone bone;
        bone.Name = spec.Name;
        bone.ParentIndex = spec.Parent;
        bones.push_back(std::move(bone));
    }
    Animation::Skeleton skeleton;
    EXPECT_TRUE(skeleton.Initialize(std::move(bones)));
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
    EXPECT_FALSE(rig.HasExtendedActions());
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

TEST(Demo001AnimationTests, ExtendedRigBuildsElevenStatesAndUpperBodyLayer)
{
    const Animation::Skeleton skeleton = MakeSkeleton();
    CharacterAnimationRig rig(MakeExtendedClips(), &skeleton);
    ASSERT_TRUE(rig.IsValid());
    EXPECT_TRUE(rig.HasExtendedActions());
    EXPECT_EQ(rig.GetStateMachine()->GetStateCount(), 11u);
    EXPECT_GT(rig.GetStateMachine()->GetTransitionCount(), 40u);

    const auto layers = rig.GetLayerStack();
    ASSERT_NE(layers, nullptr);
    EXPECT_EQ(layers->GetLayerCount(), 1u);
    const auto* overlay = layers->FindLayer("Interact");
    ASSERT_NE(overlay, nullptr);
    EXPECT_EQ(overlay->BlendMode, Animation::LayerBlendMode::Override);
    EXPECT_FLOAT_EQ(overlay->Weight, 0.0f);
    EXPECT_FLOAT_EQ(overlay->Mask.GetWeight(skeleton.GetBoneIndex("RightUpperArm")), 1.0f);
    EXPECT_FLOAT_EQ(overlay->Mask.GetWeight(skeleton.GetBoneIndex("LeftThigh")), 0.0f);
}

TEST(Demo001AnimationTests, InPlaceTurnsTriggerOnYawRateAndReturnToIdle)
{
    const Animation::Skeleton skeleton = MakeSkeleton();
    CharacterAnimationRig rig(MakeExtendedClips(), &skeleton);
    ASSERT_TRUE(rig.HasExtendedActions());

    constexpr float dt = 1.0f / 60.0f;
    Gameplay::CharacterSnapshot snapshot = MakeSnapshot(0.0f);
    for (int i = 0; i < 25; ++i)
    {
        snapshot.Yaw += 1.4f * dt;
        rig.Update(dt, snapshot);
        Animation::AnimationPose pose;
        ASSERT_TRUE(rig.Tick(dt, skeleton, pose));
    }
    EXPECT_EQ(rig.GetState(), State::TurnRight);
    EXPECT_GT(rig.GetTurnRate(), CharacterAnimationRig::kTurnRateThreshold);

    for (int i = 0; i < 40; ++i)
    {
        rig.Update(dt, snapshot);
        Animation::AnimationPose pose;
        ASSERT_TRUE(rig.Tick(dt, skeleton, pose));
    }
    EXPECT_EQ(rig.GetState(), State::Idle);

    for (int i = 0; i < 25; ++i)
    {
        snapshot.Yaw -= 1.4f * dt;
        rig.Update(dt, snapshot);
        Animation::AnimationPose pose;
        ASSERT_TRUE(rig.Tick(dt, skeleton, pose));
    }
    EXPECT_EQ(rig.GetState(), State::TurnLeft);
}

TEST(Demo001AnimationTests, HardStopPlaysAfterSuddenDeceleration)
{
    const Animation::Skeleton skeleton = MakeSkeleton();
    CharacterAnimationRig rig(MakeExtendedClips(), &skeleton);
    ASSERT_TRUE(rig.HasExtendedActions());

    Advance(rig, skeleton, MakeSnapshot(2.5f), 0.45f);
    EXPECT_EQ(rig.GetState(), State::Walk);
    Advance(rig, skeleton, MakeSnapshot(0.0f), 0.05f);
    EXPECT_EQ(rig.GetState(), State::Stop);
    EXPECT_STREQ(rig.GetStateName(), "Stop");
    EXPECT_FALSE(rig.GetStateMachine()->GetState(
        static_cast<uint32_t>(State::Stop))->Loop);

    Advance(rig, skeleton, MakeSnapshot(0.0f), 0.45f);
    EXPECT_EQ(rig.GetState(), State::Idle);
}

TEST(Demo001AnimationTests, SwimmingUsesSwimClipAndReturnsToGround)
{
    const Animation::Skeleton skeleton = MakeSkeleton();
    CharacterAnimationRig rig(MakeExtendedClips(), &skeleton);
    ASSERT_TRUE(rig.HasExtendedActions());

    Gameplay::CharacterSnapshot swimming = MakeSnapshot(1.5f, 0.0f, false);
    swimming.Swimming = true;
    swimming.State = Gameplay::MovementState::Swim;
    Advance(rig, skeleton, swimming, 0.30f);
    EXPECT_EQ(rig.GetState(), State::Swim);
    EXPECT_NEAR(rig.GetPlaybackRate(),
        1.5f / CharacterAnimationRig::kSwimNominalSpeed, 1.0e-5f);
    EXPECT_TRUE(rig.GetStateMachine()->GetState(
        static_cast<uint32_t>(State::Swim))->Loop);

    Advance(rig, skeleton, MakeSnapshot(0.0f), 0.40f);
    EXPECT_EQ(rig.GetState(), State::Idle);
}

TEST(Demo001AnimationTests, InteractOverlayBlendsUpperBodyWithoutChangingLocomotion)
{
    const Animation::Skeleton skeleton = MakeSkeleton();
    CharacterAnimationRig rig(MakeExtendedClips(), &skeleton);
    ASSERT_TRUE(rig.HasExtendedActions());

    Advance(rig, skeleton, MakeSnapshot(2.0f), 0.30f);
    EXPECT_EQ(rig.GetState(), State::Walk);
    rig.TriggerInteract();
    EXPECT_TRUE(rig.IsInteracting());

    constexpr float dt = 1.0f / 60.0f;
    float peakWeight = 0.0f;
    for (int i = 0; i < 36; ++i)
    {
        rig.Update(dt, MakeSnapshot(2.0f));
        Animation::AnimationPose pose;
        ASSERT_TRUE(rig.Tick(dt, skeleton, pose));
        peakWeight = std::max(peakWeight, rig.GetInteractLayerWeight());
        EXPECT_EQ(rig.GetState(), State::Walk);
    }
    EXPECT_GT(peakWeight, 0.8f);

    Advance(rig, skeleton, MakeSnapshot(2.0f), 0.35f);
    EXPECT_FALSE(rig.IsInteracting());
    EXPECT_FLOAT_EQ(rig.GetInteractLayerWeight(), 0.0f);
}

TEST(Demo001AnimationTests, HitInterruptsAndRecoversToLocomotion)
{
    const Animation::Skeleton skeleton = MakeSkeleton();
    CharacterAnimationRig rig(MakeExtendedClips(), &skeleton);
    ASSERT_TRUE(rig.HasExtendedActions());

    Advance(rig, skeleton, MakeSnapshot(2.0f), 0.30f);
    EXPECT_EQ(rig.GetState(), State::Walk);
    rig.TriggerInteract();
    Advance(rig, skeleton, MakeSnapshot(2.0f), 0.10f);
    EXPECT_TRUE(rig.IsInteracting());

    rig.TriggerHit();
    EXPECT_FALSE(rig.IsInteracting());
    Advance(rig, skeleton, MakeSnapshot(2.0f), 0.05f);
    EXPECT_EQ(rig.GetState(), State::Hit);

    Advance(rig, skeleton, MakeSnapshot(2.0f), 0.55f);
    EXPECT_EQ(rig.GetState(), State::Walk);
}

} // namespace
