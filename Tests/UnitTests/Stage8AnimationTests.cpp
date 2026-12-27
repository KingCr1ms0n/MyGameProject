#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <memory>
#include <vector>

#include "Animation/AnimationClip.h"
#include "Animation/AnimationController.h"
#include "Animation/Bone.h"
#include "Animation/Skeleton.h"
#include "Animation/Skinning.h"
#include "Renderer/Geometry/Mesh.h"

namespace
{

using namespace Aether::Animation;
using Aether::Math::Matrix4x4;
using Aether::Math::Vector3;
using Aether::Math::Vector4;

std::shared_ptr<AnimationClip> MakeSwingClip(const std::string& name)
{
    auto clip = std::make_shared<AnimationClip>();
    clip->Name = name;
    clip->Duration = 2.0f;
    AnimationTrack track;
    track.BoneName = "Root";
    track.Rotations.push_back({ 0.0f, { 0.0f, 0.0f, 0.0f, 1.0f } });
    track.Rotations.push_back({ 1.0f, { 0.0f, 0.70710678f, 0.0f, 0.70710678f } });
    track.Rotations.push_back({ 2.0f, { 0.0f, 0.0f, 0.0f, 1.0f } });
    clip->Tracks.push_back(std::move(track));
    return clip;
}

TEST(Stage8AnimationTests, BoneTransformMatrixRoundTrip)
{
    const BoneTransform original{
        { 1.0f, 2.0f, 3.0f },
        { 0.0f, std::sin(0.35f), 0.0f, std::cos(0.35f) },
        { 1.0f, 2.0f, 1.0f }
    };
    const Matrix4x4 matrix = original.ToMatrix();
    const BoneTransform recovered = BoneTransform::FromMatrix(matrix);
    EXPECT_NEAR(recovered.Translation.X, original.Translation.X, 1e-5f);
    EXPECT_NEAR(recovered.Translation.Y, original.Translation.Y, 1e-5f);
    EXPECT_NEAR(recovered.Translation.Z, original.Translation.Z, 1e-5f);
    EXPECT_NEAR(recovered.Scale.X, original.Scale.X, 1e-5f);
    EXPECT_NEAR(recovered.Scale.Y, original.Scale.Y, 1e-5f);
    EXPECT_NEAR(recovered.Scale.Z, original.Scale.Z, 1e-5f);
    const Vector3 p = Vector3(1.0f, 0.0f, 0.0f) * matrix;
    const Vector3 q = Vector3(1.0f, 0.0f, 0.0f) * recovered.ToMatrix();
    EXPECT_NEAR(p.X, q.X, 1e-4f);
    EXPECT_NEAR(p.Y, q.Y, 1e-4f);
    EXPECT_NEAR(p.Z, q.Z, 1e-4f);
}

TEST(Stage8AnimationTests, SkeletonRestPoseProducesIdentitySkinning)
{
    Bone root;
    root.Name = "Root";
    Bone child;
    child.Name = "Child";
    child.ParentIndex = 0;
    child.RestTranslation = { 0.0f, 2.0f, 0.0f };

    Skeleton skeleton;
    ASSERT_TRUE(skeleton.Initialize({ root, child }));
    EXPECT_EQ(skeleton.GetBoneIndex("Child"), 1);
    EXPECT_EQ(skeleton.GetBoneIndex("Missing"), -1);

    std::vector<Matrix4x4> globals;
    ASSERT_TRUE(skeleton.ComputeGlobalMatrices(skeleton.GetRestPose(), globals));
    skeleton.SetInverseBindPose(0, globals[0].Invert());
    skeleton.SetInverseBindPose(1, globals[1].Invert());

    std::vector<Matrix4x4> skinning;
    ASSERT_TRUE(skeleton.ComputeSkinningMatrices(skeleton.GetRestPose(), skinning));
    for (std::size_t i = 0; i < skinning.size(); ++i)
    {
        for (uint32_t e = 0; e < 16; ++e)
        {
            EXPECT_NEAR(skinning[i][e], Matrix4x4::Identity()[e], 1e-4f);
        }
    }
}

TEST(Stage8AnimationTests, ClipSamplingInterpolatesAndLoops)
{
    AnimationClip clip;
    clip.Duration = 2.0f;
    clip.Loop = true;
    AnimationTrack track;
    track.BoneName = "Root";
    track.Translations.push_back({ 0.0f, { 0.0f, 0.0f, 0.0f } });
    track.Translations.push_back({ 2.0f, { 4.0f, 0.0f, 0.0f } });
    clip.Tracks.push_back(track);

    Skeleton skeleton;
    Bone root;
    root.Name = "Root";
    ASSERT_TRUE(skeleton.Initialize({ root }));

    std::vector<BoneTransform> pose;
    ASSERT_TRUE(clip.Sample(1.0f, skeleton, pose));
    EXPECT_NEAR(pose[0].Translation.X, 2.0f, 1e-5f);
    ASSERT_TRUE(clip.Sample(3.0f, skeleton, pose)); // wraps to 1.0s
    EXPECT_NEAR(pose[0].Translation.X, 2.0f, 1e-5f);
}

TEST(Stage8AnimationTests, ControllerCrossFadeBlendsClips)
{
    auto clipA = std::make_shared<AnimationClip>();
    clipA->Duration = 1.0f;
    AnimationTrack trackA;
    trackA.BoneName = "Root";
    trackA.Translations.push_back({ 0.0f, { 0.0f, 0.0f, 0.0f } });
    trackA.Translations.push_back({ 1.0f, { 0.0f, 0.0f, 0.0f } });
    clipA->Tracks.push_back(trackA);

    auto clipB = std::make_shared<AnimationClip>();
    clipB->Duration = 1.0f;
    AnimationTrack trackB;
    trackB.BoneName = "Root";
    trackB.Translations.push_back({ 0.0f, { 10.0f, 0.0f, 0.0f } });
    trackB.Translations.push_back({ 1.0f, { 10.0f, 0.0f, 0.0f } });
    clipB->Tracks.push_back(trackB);

    Skeleton skeleton;
    Bone root;
    root.Name = "Root";
    ASSERT_TRUE(skeleton.Initialize({ root }));

    AnimationController controller;
    controller.SetClips({ clipA, clipB });
    AnimationPose pose;
    ASSERT_TRUE(controller.Update(0.0f, skeleton, pose));
    EXPECT_NEAR(pose.Bones[0].Translation.X, 0.0f, 1e-5f);

    ASSERT_TRUE(controller.Play(1, 1.0f));
    ASSERT_TRUE(controller.IsBlending());
    ASSERT_TRUE(controller.Update(0.25f, skeleton, pose));
    EXPECT_NEAR(controller.GetBlendAlpha(), 0.25f, 1e-5f);
    EXPECT_NEAR(pose.Bones[0].Translation.X, 2.5f, 1e-4f);

    ASSERT_TRUE(controller.Update(0.75f, skeleton, pose));
    EXPECT_FALSE(controller.IsBlending());
    EXPECT_NEAR(pose.Bones[0].Translation.X, 10.0f, 1e-4f);
}

TEST(Stage8AnimationTests, LinearBlendSkinningDeformsPositionAndNormal)
{
    std::vector<Aether::Renderer::Vertex> vertices(1);
    vertices[0].Position = { 1.0f, 0.0f, 0.0f };
    vertices[0].Normal = { 0.0f, 1.0f, 0.0f };
    vertices[0].Tangent = { 1.0f, 0.0f, 0.0f, 1.0f };
    std::vector<SkinVertexWeights> weights(1);
    weights[0].JointIndices = { 0, 1, 0, 0 };
    weights[0].Weights = { 0.5f, 0.5f, 0.0f, 0.0f };

    const Matrix4x4 rotate90Y = BoneTransform{
        {}, { 0.0f, std::sin(0.5f * 3.14159265f * 0.5f), 0.0f,
              std::cos(0.5f * 3.14159265f * 0.5f) }, { 1.0f, 1.0f, 1.0f }
    }.ToMatrix();
    const std::vector<Matrix4x4> skinning = { Matrix4x4::Identity(), rotate90Y };
    ASSERT_TRUE(DeformVertices(vertices, weights, skinning));
    // Half of (1,0,0) plus half of its +90 deg left-handed Y rotation (0,0,-1).
    EXPECT_NEAR(vertices[0].Position.X, 0.5f, 1e-4f);
    EXPECT_NEAR(vertices[0].Position.Y, 0.0f, 1e-4f);
    EXPECT_NEAR(vertices[0].Position.Z, -0.5f, 1e-4f);
    EXPECT_NEAR(vertices[0].Normal.Length(), 1.0f, 1e-4f);
}

} // namespace
