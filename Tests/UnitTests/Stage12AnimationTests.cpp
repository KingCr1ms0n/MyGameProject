#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "Animation/AnimationLayer.h"
#include "Animation/AnimationMath.h"
#include "Animation/AnimationParameters.h"
#include "Animation/AnimationStateMachine.h"
#include "Animation/BlendTree.h"
#include "Animation/InverseKinematics.h"
#include "Animation/RootMotion.h"
#include "Animation/Skeleton.h"
#include "Animation/Skinning.h"
#include "Renderer/Geometry/Mesh.h"

namespace
{

using namespace Aether::Animation;
using Aether::Math::Matrix4x4;
using Aether::Math::Vector2;
using Aether::Math::Vector3;
using Aether::Math::Vector4;
using Aether::Renderer::Vertex;

constexpr float kPi = 3.14159265358979323846f;

Skeleton MakeTestSkeleton(
    const std::vector<std::string>& names,
    const std::vector<int32_t>& parents,
    const std::vector<Vector3>& restTranslations)
{
    Skeleton skeleton;
    std::vector<Bone> bones;
    for (std::size_t i = 0; i < names.size(); ++i)
    {
        Bone bone;
        bone.Name = names[i];
        bone.ParentIndex = i < parents.size() ? parents[i] : -1;
        bone.RestTranslation = i < restTranslations.size() ? restTranslations[i] : Vector3{};
        bones.push_back(std::move(bone));
    }
    EXPECT_TRUE(skeleton.Initialize(std::move(bones)));
    std::vector<Matrix4x4> globals;
    EXPECT_TRUE(skeleton.ComputeGlobalMatrices(skeleton.GetRestPose(), globals));
    for (std::size_t i = 0; i < globals.size(); ++i)
    {
        skeleton.SetInverseBindPose(static_cast<uint32_t>(i), globals[i].Invert());
    }
    return skeleton;
}

std::shared_ptr<AnimationClip> MakeConstantClip(
    const std::string& name, const std::string& bone,
    const Vector3& translation = {},
    const Vector4& rotation = { 0.0f, 0.0f, 0.0f, 1.0f })
{
    auto clip = std::make_shared<AnimationClip>();
    clip->Name = name;
    clip->Duration = 2.0f;
    clip->Loop = true;
    AnimationTrack track;
    track.BoneName = bone;
    track.Translations.push_back({ 0.0f, translation });
    track.Translations.push_back({ 2.0f, translation });
    if (std::fabs(rotation.W) > 0.0f || rotation.X != 0.0f ||
        rotation.Y != 0.0f || rotation.Z != 0.0f)
    {
        track.Rotations.push_back({ 0.0f, rotation });
        track.Rotations.push_back({ 2.0f, rotation });
    }
    clip->Tracks.push_back(std::move(track));
    return clip;
}

struct GpuFloat4
{
    float X, Y, Z, W;
};

float JointAsFloat(uint32_t joint) noexcept
{
    float value = 0.0f;
    std::memcpy(&value, &joint, sizeof(float));
    return value;
}

uint32_t FloatAsJoint(float value) noexcept
{
    uint32_t joint = 0;
    std::memcpy(&joint, &value, sizeof(float));
    return joint;
}

// CPU reference implementation of Skinning.hlsl SkinMain using the exact
// float4 packing uploaded by AnimationSystem::RebuildGpuSkinBindings.
void SimulateSkinShader(
    const std::vector<GpuFloat4>& rest,
    const std::vector<GpuFloat4>& weights,
    const std::vector<GpuFloat4>& bones,
    uint32_t vertexOffset, uint32_t boneOffset,
    uint32_t vertexCount, uint32_t boneCount,
    std::vector<GpuFloat4>& outVertices)
{
    const auto row = [&bones, boneOffset](uint32_t bone, uint32_t r) -> Vector3
    {
        const GpuFloat4& f = bones[(boneOffset + bone) * 4u + r];
        return { f.X, f.Y, f.Z };
    };
    const auto point = [&row](const Vector3& v, uint32_t bone) -> Vector3
    {
        return row(bone, 0) * v.X + row(bone, 1) * v.Y +
               row(bone, 2) * v.Z + row(bone, 3);
    };
    const auto direction = [&row](const Vector3& v, uint32_t bone) -> Vector3
    {
        return row(bone, 0) * v.X + row(bone, 1) * v.Y + row(bone, 2) * v.Z;
    };

    outVertices.resize(static_cast<std::size_t>(vertexOffset + vertexCount) * 4u);
    for (uint32_t i = 0; i < vertexCount; ++i)
    {
        const uint32_t gv = vertexOffset + i;
        const GpuFloat4 v0 = rest[gv * 4u + 0u];
        const GpuFloat4 v1 = rest[gv * 4u + 1u];
        const GpuFloat4 v2 = rest[gv * 4u + 2u];
        const GpuFloat4 v3 = rest[gv * 4u + 3u];
        const Vector3 position{ v0.X, v0.Y, v0.Z };
        const Vector3 normal{ v0.W, v1.X, v1.Y };
        const Vector3 tangent{ v2.X, v2.Y, v2.Z };

        const GpuFloat4 jointFloats = weights[gv * 2u + 0u];
        const GpuFloat4 w = weights[gv * 2u + 1u];
        const std::array<uint32_t, 4> joints = {
            FloatAsJoint(jointFloats.X), FloatAsJoint(jointFloats.Y),
            FloatAsJoint(jointFloats.Z), FloatAsJoint(jointFloats.W)
        };
        const std::array<float, 4> ws = { w.X, w.Y, w.Z, w.W };
        const float total = ws[0] + ws[1] + ws[2] + ws[3];
        if (total <= 1e-6f)
        {
            outVertices[gv * 4u + 0u] = v0;
            outVertices[gv * 4u + 1u] = v1;
            outVertices[gv * 4u + 2u] = v2;
            outVertices[gv * 4u + 3u] = v3;
            continue;
        }
        Vector3 p{}, n{}, t{};
        for (uint32_t k = 0; k < 4u; ++k)
        {
            const float weight = ws[k] / total;
            if (weight <= 1e-6f || joints[k] >= boneCount) continue;
            p = p + point(position, joints[k]) * weight;
            n = n + direction(normal, joints[k]) * weight;
            t = t + direction(tangent, joints[k]) * weight;
        }
        const float nLen = n.Length();
        const Vector3 fn = nLen > 1e-6f ? n / nLen : Vector3::UnitY();
        const float tLen = t.Length();
        const Vector3 ft = tLen > 1e-6f ? t / tLen : Vector3::UnitX();
        outVertices[gv * 4u + 0u] = { p.X, p.Y, p.Z, fn.X };
        outVertices[gv * 4u + 1u] = { fn.Y, fn.Z, v1.Z, v1.W };
        outVertices[gv * 4u + 2u] = { ft.X, ft.Y, ft.Z, v2.W };
        outVertices[gv * 4u + 3u] = v3;
    }
}

} // namespace

TEST(Stage12AnimationTests, StateMachineParameterTransitionCrossFades)
{
    Skeleton skeleton = MakeTestSkeleton({ "Root" }, { -1 }, {});
    auto idle = MakeConstantClip("Idle", "Root", { 0.0f, 0.0f, 0.0f });
    auto run = MakeConstantClip("Run", "Root", { 10.0f, 0.0f, 0.0f });

    AnimationStateMachine machine;
    std::vector<uint32_t> entered;
    std::vector<uint32_t> exited;
    machine.SetOnStateEnter([&](uint32_t id) { entered.push_back(id); });
    machine.SetOnStateExit([&](uint32_t id) { exited.push_back(id); });

    const uint32_t idleId = machine.AddState({ 0, "Idle", idle, 1.0f, true });
    const uint32_t runId = machine.AddState({ 0, "Run", run, 1.0f, true });
    ASSERT_EQ(idleId, 0u);
    ASSERT_EQ(runId, 1u);

    StateTransition transition;
    transition.FromState = idleId;
    transition.ToState = runId;
    transition.FadeDuration = 1.0f;
    transition.Conditions.push_back({ "Speed", ParameterConditionOp::Greater, 0.5f });
    ASSERT_TRUE(machine.AddTransition(transition));

    AnimationPose pose;
    machine.SetParameter("Speed", 0.2f);
    ASSERT_TRUE(machine.Tick(0.1f, skeleton, pose));
    EXPECT_EQ(machine.GetCurrentStateId(), idleId);
    EXPECT_EQ(machine.GetFiredTransitionCount(), 0u);

    machine.SetParameter("Speed", 0.8f);
    ASSERT_TRUE(machine.Tick(0.5f, skeleton, pose));
    EXPECT_EQ(machine.GetCurrentStateId(), runId);
    EXPECT_NEAR(machine.GetBlendAlpha(), 0.5f, 1e-5f);
    EXPECT_TRUE(machine.IsBlending());
    EXPECT_NEAR(pose.Bones[0].Translation.X, 5.0f, 1e-3f);
    ASSERT_EQ(exited.size(), 1u);
    ASSERT_EQ(entered.size(), 2u);
    EXPECT_EQ(entered.back(), runId);

    ASSERT_TRUE(machine.Tick(0.5f, skeleton, pose));
    EXPECT_FALSE(machine.IsBlending());
    EXPECT_NEAR(pose.Bones[0].Translation.X, 10.0f, 1e-3f);
    EXPECT_EQ(machine.GetFiredTransitionCount(), 1u);
}

TEST(Stage12AnimationTests, StateMachineRespectsExitTimeAndPriority)
{
    Skeleton skeleton = MakeTestSkeleton({ "Root" }, { -1 }, {});
    auto idle = MakeConstantClip("Idle", "Root", { 0.0f, 0.0f, 0.0f });
    auto walk = MakeConstantClip("Walk", "Root", { 3.0f, 0.0f, 0.0f });
    auto run = MakeConstantClip("Run", "Root", { 8.0f, 0.0f, 0.0f });

    AnimationStateMachine machine;
    const uint32_t idleId = machine.AddState({ 0, "Idle", idle });
    const uint32_t walkId = machine.AddState({ 0, "Walk", walk });
    const uint32_t runId = machine.AddState({ 0, "Run", run });

    StateTransition low;
    low.FromState = idleId;
    low.ToState = walkId;
    low.Priority = 1;
    low.Conditions.push_back({ "Go", ParameterConditionOp::Greater, 0.5f });
    ASSERT_TRUE(machine.AddTransition(low));

    StateTransition high = low;
    high.ToState = runId;
    high.Priority = 10;
    high.HasExitTime = true;
    high.ExitTime = 0.3f;
    ASSERT_TRUE(machine.AddTransition(high));

    AnimationPose pose;
    machine.SetParameter("Go", 1.0f);
    ASSERT_TRUE(machine.Tick(0.1f, skeleton, pose));
    EXPECT_EQ(machine.GetCurrentStateId(), walkId);

    ASSERT_TRUE(machine.SetState(idleId));
    ASSERT_TRUE(machine.Tick(0.4f, skeleton, pose));
    EXPECT_EQ(machine.GetCurrentStateId(), runId);
    EXPECT_NEAR(machine.GetStateTime(), 0.4f, 1e-4f);
}

TEST(Stage12AnimationTests, StateMachineInterruptedFadeStaysContinuous)
{
    Skeleton skeleton = MakeTestSkeleton({ "Root" }, { -1 }, {});
    auto a = MakeConstantClip("A", "Root", { 0.0f, 0.0f, 0.0f });
    auto b = MakeConstantClip("B", "Root", { 10.0f, 0.0f, 0.0f });
    auto c = MakeConstantClip("C", "Root", { 20.0f, 0.0f, 0.0f });

    AnimationStateMachine machine;
    const uint32_t aId = machine.AddState({ 0, "A", a });
    const uint32_t bId = machine.AddState({ 0, "B", b });
    const uint32_t cId = machine.AddState({ 0, "C", c });

    StateTransition ab{};
    ab.FromState = aId; ab.ToState = bId; ab.FadeDuration = 1.0f;
    ab.Conditions.push_back({ "GoB", ParameterConditionOp::Greater, 0.5f });
    StateTransition bc{};
    bc.FromState = bId; bc.ToState = cId; bc.FadeDuration = 1.0f;
    bc.Conditions.push_back({ "GoC", ParameterConditionOp::Greater, 0.5f });
    ASSERT_TRUE(machine.AddTransition(ab));
    ASSERT_TRUE(machine.AddTransition(bc));

    AnimationPose pose;
    machine.SetParameter("GoB", 1.0f);
    ASSERT_TRUE(machine.Tick(0.25f, skeleton, pose));
    EXPECT_NEAR(pose.Bones[0].Translation.X, 2.5f, 1e-3f);

    machine.SetParameter("GoC", 1.0f);
    ASSERT_TRUE(machine.Tick(0.0f, skeleton, pose));
    EXPECT_EQ(machine.GetCurrentStateId(), cId);
    EXPECT_NEAR(pose.Bones[0].Translation.X, 2.5f, 1e-3f);
}

TEST(Stage12AnimationTests, BlendTree1DWeightsInterpolateAndClamp)
{
    BlendTree tree;
    tree.SetType(BlendTreeType::OneD);
    tree.SetParameterNames("Speed");
    ASSERT_TRUE(tree.AddNode({ "Idle", MakeConstantClip("Idle", "Root"), 0.0f }));
    ASSERT_TRUE(tree.AddNode({ "Walk", MakeConstantClip("Walk", "Root"), 0.5f }));
    ASSERT_TRUE(tree.AddNode({ "Run", MakeConstantClip("Run", "Root"), 1.0f }));

    std::vector<float> weights;
    AnimationParameters params;
    params.Set("Speed", 0.25f);
    ASSERT_TRUE(tree.ComputeWeights(params, weights));
    ASSERT_EQ(weights.size(), 3u);
    EXPECT_NEAR(weights[0], 0.5f, 1e-5f);
    EXPECT_NEAR(weights[1], 0.5f, 1e-5f);
    EXPECT_NEAR(weights[2], 0.0f, 1e-5f);

    params.Set("Speed", 0.75f);
    ASSERT_TRUE(tree.ComputeWeights(params, weights));
    EXPECT_NEAR(weights[1], 0.5f, 1e-5f);
    EXPECT_NEAR(weights[2], 0.5f, 1e-5f);

    params.Set("Speed", -3.0f);
    ASSERT_TRUE(tree.ComputeWeights(params, weights));
    EXPECT_NEAR(weights[0], 1.0f, 1e-5f);

    params.Set("Speed", 5.0f);
    ASSERT_TRUE(tree.ComputeWeights(params, weights));
    EXPECT_NEAR(weights[2], 1.0f, 1e-5f);
}

TEST(Stage12AnimationTests, BlendTree2DWeightsTriangleAndQuad)
{
    BlendTree triangle;
    triangle.SetType(BlendTreeType::TwoD);
    triangle.SetParameterNames("X", "Y");
    BlendNode n0{ "A", MakeConstantClip("A", "Root"), 0.0f, { 0.0f, 0.0f } };
    BlendNode n1{ "B", MakeConstantClip("B", "Root"), 0.0f, { 1.0f, 0.0f } };
    BlendNode n2{ "C", MakeConstantClip("C", "Root"), 0.0f, { 0.0f, 1.0f } };
    ASSERT_TRUE(triangle.AddNode(n0));
    ASSERT_TRUE(triangle.AddNode(n1));
    ASSERT_TRUE(triangle.AddNode(n2));

    AnimationParameters params;
    params.Set("X", 0.25f);
    params.Set("Y", 0.25f);
    std::vector<float> weights;
    ASSERT_TRUE(triangle.ComputeWeights(params, weights));
    EXPECT_NEAR(weights[0], 0.5f, 1e-4f);
    EXPECT_NEAR(weights[1], 0.25f, 1e-4f);
    EXPECT_NEAR(weights[2], 0.25f, 1e-4f);

    params.Set("X", -2.0f);
    params.Set("Y", -2.0f);
    ASSERT_TRUE(triangle.ComputeWeights(params, weights));
    float sum = 0.0f;
    for (float w : weights)
    {
        EXPECT_GE(w, 0.0f);
        sum += w;
    }
    EXPECT_NEAR(sum, 1.0f, 1e-4f);

    BlendTree quad;
    quad.SetType(BlendTreeType::TwoD);
    quad.SetParameterNames("X", "Y");
    ASSERT_TRUE(quad.AddNode({ "BL", MakeConstantClip("BL", "Root"), 0.0f, { 0.0f, 0.0f } }));
    ASSERT_TRUE(quad.AddNode({ "BR", MakeConstantClip("BR", "Root"), 0.0f, { 1.0f, 0.0f } }));
    ASSERT_TRUE(quad.AddNode({ "TL", MakeConstantClip("TL", "Root"), 0.0f, { 0.0f, 1.0f } }));
    ASSERT_TRUE(quad.AddNode({ "TR", MakeConstantClip("TR", "Root"), 0.0f, { 1.0f, 1.0f } }));
    params.Set("X", 0.25f);
    params.Set("Y", 0.75f);
    ASSERT_TRUE(quad.ComputeWeights(params, weights));
    EXPECT_NEAR(weights[0], 0.1875f, 1e-5f);
    EXPECT_NEAR(weights[1], 0.0625f, 1e-5f);
    EXPECT_NEAR(weights[2], 0.5625f, 1e-5f);
    EXPECT_NEAR(weights[3], 0.1875f, 1e-5f);
}

TEST(Stage12AnimationTests, BlendTreeEvaluatesWeightedPoseAndSkinning)
{
    Skeleton skeleton = MakeTestSkeleton({ "Root" }, { -1 }, {});
    BlendTree tree;
    tree.SetType(BlendTreeType::OneD);
    tree.SetParameterNames("Blend");
    ASSERT_TRUE(tree.AddNode({ "A", MakeConstantClip("A", "Root", { 0.0f, 0.0f, 0.0f }), 0.0f }));
    ASSERT_TRUE(tree.AddNode({ "B", MakeConstantClip("B", "Root", { 10.0f, 0.0f, 0.0f }), 1.0f }));

    AnimationParameters params;
    params.Set("Blend", 0.5f);
    AnimationPose pose;
    std::vector<Matrix4x4> skinning;
    ASSERT_TRUE(tree.EvaluateAt(0.0f, params, skeleton, pose, &skinning));
    EXPECT_NEAR(pose.Bones[0].Translation.X, 5.0f, 1e-4f);
    ASSERT_EQ(skinning.size(), 1u);
    EXPECT_NEAR(skinning[0].At(3, 0), 5.0f, 1e-4f);

    params.Set("Blend", 1.0f);
    ASSERT_TRUE(tree.Evaluate(0.25f, params, skeleton, pose));
    EXPECT_NEAR(pose.Bones[0].Translation.X, 10.0f, 1e-4f);
}

TEST(Stage12AnimationTests, AnimationLayerOverrideUsesBoneMask)
{
    Skeleton skeleton = MakeTestSkeleton(
        { "Root", "Child" }, { -1, 0 }, { { 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f } });
    AnimationPose base;
    base.Bones = {
        { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } },
        { { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } }
    };
    AnimationLayer layer;
    layer.Name = "UpperBody";
    layer.Weight = 1.0f;
    layer.BlendMode = LayerBlendMode::Override;
    layer.Mask = BoneMask::FromBoneNames(skeleton, { "Root" });
    layer.Pose.Bones = {
        { { 4.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } },
        { { 9.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } }
    };

    AnimationPose result;
    ASSERT_TRUE(CompositeLayerPose(base, layer, skeleton, result));
    EXPECT_NEAR(result.Bones[0].Translation.X, 4.0f, 1e-5f);
    EXPECT_NEAR(result.Bones[1].Translation.X, 0.0f, 1e-5f);
    EXPECT_NEAR(result.Bones[1].Translation.Y, 1.0f, 1e-5f);
}

TEST(Stage12AnimationTests, AnimationLayerAdditiveAppliesDeltaRelativeToReference)
{
    Skeleton skeleton = MakeTestSkeleton({ "Root" }, { -1 }, {});
    AnimationPose base;
    base.Bones = { { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } } };
    AnimationLayer layer;
    layer.Name = "Lean";
    layer.Weight = 0.5f;
    layer.BlendMode = LayerBlendMode::Additive;
    layer.AdditiveReference.Bones = { { { 0.0f, 1.0f, 0.0f },
        { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } } };
    layer.Pose.Bones = { { { 0.0f, 3.0f, 0.0f },
        QuaternionFromAxisAngle(Vector3::UnitY(), 0.5f * kPi), { 1.0f, 1.0f, 1.0f } } };

    AnimationPose result;
    ASSERT_TRUE(CompositeLayerPose(base, layer, skeleton, result));
    EXPECT_NEAR(result.Bones[0].Translation.Y, 1.0f, 1e-5f);
    const Vector3 forward = RotateVectorByQuaternion(result.Bones[0].Rotation, Vector3::UnitZ());
    EXPECT_NEAR(forward.X, std::sin(0.25f * kPi), 1e-4f);
    EXPECT_NEAR(forward.Z, std::cos(0.25f * kPi), 1e-4f);
}

TEST(Stage12AnimationTests, AnimationLayerStackCompositesInOrder)
{
    Skeleton skeleton = MakeTestSkeleton({ "Root" }, { -1 }, {});
    AnimationPose base;
    base.Bones = { { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } } };

    AnimationLayer overrideLayer;
    overrideLayer.Name = "Locomotion";
    overrideLayer.Pose.Bones = { { { 4.0f, 0.0f, 0.0f },
        { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } } };
    AnimationLayer additiveLayer;
    additiveLayer.Name = "Flinch";
    additiveLayer.BlendMode = LayerBlendMode::Additive;
    additiveLayer.Pose.Bones = { { { 2.0f, 0.0f, 0.0f },
        { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } } };

    AnimationLayerStack stack;
    ASSERT_TRUE(stack.AddLayer(overrideLayer));
    ASSERT_TRUE(stack.AddLayer(additiveLayer));
    EXPECT_FALSE(stack.AddLayer(additiveLayer));

    AnimationPose result;
    ASSERT_TRUE(stack.Composite(base, skeleton, result));
    EXPECT_NEAR(result.Bones[0].Translation.X, 6.0f, 1e-5f);
    ASSERT_TRUE(stack.SetLayerWeight("Flinch", 0.0f));
    ASSERT_TRUE(stack.Composite(base, skeleton, result));
    EXPECT_NEAR(result.Bones[0].Translation.X, 4.0f, 1e-5f);
    ASSERT_TRUE(stack.RemoveLayer("Flinch"));
    EXPECT_EQ(stack.GetLayerCount(), 1u);
}

TEST(Stage12AnimationTests, TwoBoneIKSolverConvergesToReachableTarget)
{
    TwoBoneIKChain chain;
    chain.RootPosition = { 0.0f, 0.0f, 0.0f };
    chain.JointPosition = { 0.0f, 1.0f, 0.0f };
    chain.EndPosition = { 0.0f, 2.0f, 0.0f };
    chain.PoleVector = { 0.0f, 0.0f, -1.0f };
    chain.UpperLength = 1.0f;
    chain.LowerLength = 1.0f;

    TwoBoneIKResult result;
    const Vector3 target{ 0.5f, 1.5f, 0.0f };
    ASSERT_TRUE(SolveTwoBoneIK(chain, target, result, 8, 1e-4f));
    EXPECT_TRUE(result.Reached);
    EXPECT_LT(result.Error, 1e-4f);
    EXPECT_NEAR((result.JointPosition - chain.RootPosition).Length(), 1.0f, 1e-4f);
    EXPECT_NEAR((result.EndPosition - result.JointPosition).Length(), 1.0f, 1e-4f);
    EXPECT_NEAR(result.EndPosition.X, target.X, 1e-4f);
    EXPECT_NEAR(result.EndPosition.Y, target.Y, 1e-4f);
    EXPECT_NEAR(result.EndPosition.Z, target.Z, 1e-4f);
}

TEST(Stage12AnimationTests, TwoBoneIKUnreachableTargetClampsAndKeepsPoleSide)
{
    TwoBoneIKChain chain;
    chain.RootPosition = { 0.0f, 0.0f, 0.0f };
    chain.JointPosition = { 0.0f, 1.0f, 0.0f };
    chain.EndPosition = { 0.0f, 2.0f, 0.0f };
    chain.PoleVector = { 0.0f, 0.0f, -2.0f };
    chain.UpperLength = 1.0f;
    chain.LowerLength = 1.0f;

    TwoBoneIKResult result;
    const Vector3 target{ 0.5f, 6.0f, 0.0f };
    ASSERT_TRUE(SolveTwoBoneIK(chain, target, result, 8, 1e-4f));
    EXPECT_NEAR((result.EndPosition - chain.RootPosition).Length(), 2.0f, 1e-3f);
    EXPECT_LT(result.JointPosition.Z, 0.0f);
    EXPECT_GT(result.Error, 3.0f);
}

TEST(Stage12AnimationTests, TwoBoneIKPoseSpaceApplicationConverges)
{
    Skeleton skeleton = MakeTestSkeleton(
        { "Upper", "Lower", "End" }, { -1, 0, 1 },
        { { 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f } });
    AnimationPose pose;
    pose.Bones = skeleton.GetRestPose();

    TwoBoneIKPoseConfig config;
    config.UpperBone = 0;
    config.LowerBone = 1;
    config.EndBone = 2;
    config.TargetLocal = { 1.0f, 1.0f, 0.0f };
    config.PoleLocal = { 0.0f, 0.0f, -1.0f };
    config.MaxIterations = 8;
    config.Tolerance = 1e-3f;

    TwoBoneIKResult result;
    ASSERT_TRUE(ApplyTwoBoneIKToPose(skeleton, pose, config, &result));
    std::vector<Matrix4x4> globals;
    ASSERT_TRUE(skeleton.ComputeGlobalMatrices(pose.Bones, globals));
    const Vector3 finalEnd = globals[2].TransformPoint({});
    EXPECT_LT((finalEnd - config.TargetLocal).Length(), 1e-2f);
    EXPECT_LT(result.Error, 1e-2f);
}

TEST(Stage12AnimationTests, RootMotionExtractorComputesTranslationAndYaw)
{
    Skeleton skeleton = MakeTestSkeleton({ "Root" }, { -1 }, {});
    AnimationPose previous;
    previous.Bones = { { { 0.0f, 0.0f, 0.0f },
        { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } } };
    AnimationPose current;
    current.Bones = { { { 0.0f, 0.0f, 1.0f },
        QuaternionFromAxisAngle(Vector3::UnitY(), 0.5f * kPi), { 1.0f, 1.0f, 1.0f } } };

    RootMotionExtractor extractor;
    RootMotionFlags flags;
    flags.TranslationY = true;
    ASSERT_TRUE(extractor.Configure("Root", flags, 1.0f));
    const RootMotionDelta delta = extractor.ExtractDelta(skeleton, previous, current);
    EXPECT_NEAR(delta.Translation.Z, 1.0f, 1e-5f);
    EXPECT_NEAR(delta.Translation.X, 0.0f, 1e-5f);
    EXPECT_NEAR(delta.YawRadians, 0.5f * kPi, 1e-4f);
}

TEST(Stage12AnimationTests, RootMotionControllerIntegratesDisplacementAndRotation)
{
    Skeleton skeleton = MakeTestSkeleton({ "Root" }, { -1 }, {});
    RootMotionExtractor extractor;
    ASSERT_TRUE(extractor.Configure("Root"));

    RootMotionController controller;
    controller.SetExtractor(extractor);
    controller.Reset({ 1.0f, 0.0f, 2.0f }, 0.0f);

    AnimationPose previous;
    previous.Bones = { { {}, { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } } };
    AnimationPose current;
    current.Bones = { { { 0.0f, 0.0f, 2.0f },
        QuaternionFromAxisAngle(Vector3::UnitY(), 0.5f * kPi), { 1.0f, 1.0f, 1.0f } } };

    ASSERT_TRUE(controller.Update(0.1f, skeleton, previous, current));
    EXPECT_NEAR(controller.GetPosition().X, 1.0f, 1e-5f);
    EXPECT_NEAR(controller.GetPosition().Z, 4.0f, 1e-5f);
    EXPECT_NEAR(controller.GetYawRadians(), 0.5f * kPi, 1e-5f);

    ASSERT_TRUE(controller.Update(0.1f, skeleton, previous, current));
    EXPECT_NEAR(controller.GetPosition().X, 3.0f, 1e-5f);
    EXPECT_NEAR(controller.GetPosition().Z, 4.0f, 1e-5f);
    EXPECT_NEAR(controller.GetYawRadians(), kPi, 1e-5f);
    EXPECT_NEAR(controller.GetTotalDelta().Translation.X, 2.0f, 1e-5f);
    EXPECT_NEAR(controller.GetElapsedTime(), 0.2f, 1e-5f);

    const Vector3 origin = controller.GetRootTransform().TransformPoint({});
    EXPECT_NEAR(origin.X, 3.0f, 1e-5f);
    EXPECT_NEAR(origin.Z, 4.0f, 1e-5f);
}

TEST(Stage12AnimationTests, RootMotionFlagsGateChannelsAndScale)
{
    RootMotionFlags flags;
    flags.TranslationX = false;
    flags.TranslationZ = true;
    flags.RotationY = false;
    RootMotionExtractor extractor;
    ASSERT_TRUE(extractor.Configure("", flags, 2.0f));

    AnimationPose previous;
    previous.Bones = { { {}, { 0.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 1.0f } } };
    AnimationPose current;
    current.Bones = { { { 3.0f, 0.0f, 1.0f },
        QuaternionFromAxisAngle(Vector3::UnitY(), 0.4f), { 1.0f, 1.0f, 1.0f } } };

    const RootMotionDelta delta = extractor.ExtractDelta(previous, current);
    EXPECT_NEAR(delta.Translation.X, 0.0f, 1e-5f);
    EXPECT_NEAR(delta.Translation.Z, 2.0f, 1e-5f);
    EXPECT_NEAR(delta.YawRadians, 0.0f, 1e-5f);
}

TEST(Stage12AnimationTests, QuaternionHelpersMatchRowVectorBoneMatrices)
{
    const Vector4 q = QuaternionFromAxisAngle(Vector3::UnitY(), 0.7f);
    const Vector3 v{ 1.0f, 0.0f, 0.0f };
    const BoneTransform transform{ {}, q, { 1.0f, 1.0f, 1.0f } };
    const Vector3 byMatrix = transform.ToMatrix().TransformPoint(v);
    const Vector3 byQuaternion = RotateVectorByQuaternion(q, v);
    EXPECT_NEAR(byMatrix.X, byQuaternion.X, 1e-5f);
    EXPECT_NEAR(byMatrix.Y, byQuaternion.Y, 1e-5f);
    EXPECT_NEAR(byMatrix.Z, byQuaternion.Z, 1e-5f);

    const Vector4 q2 = QuaternionFromAxisAngle(Vector3::UnitX(), 0.4f);
    const BoneTransform second{ {}, q2, { 1.0f, 1.0f, 1.0f } };
    const Vector3 byMatrixSequential = v * transform.ToMatrix() * second.ToMatrix();
    const Matrix4x4 composed = transform.ToMatrix() * second.ToMatrix();
    const Vector3 byComposed = composed.TransformPoint(v);
    const Vector4 composedQuat = MultiplyQuaternions(q2, q);
    const Vector3 byComposedQuat = RotateVectorByQuaternion(composedQuat, v);
    EXPECT_NEAR(byMatrixSequential.X, byComposed.X, 1e-5f);
    EXPECT_NEAR(byMatrixSequential.Y, byComposed.Y, 1e-5f);
    EXPECT_NEAR(byMatrixSequential.Z, byComposed.Z, 1e-5f);
    EXPECT_NEAR(byComposed.X, byComposedQuat.X, 1e-5f);
    EXPECT_NEAR(byComposed.Y, byComposedQuat.Y, 1e-5f);
    EXPECT_NEAR(byComposed.Z, byComposedQuat.Z, 1e-5f);
}

TEST(Stage12AnimationTests, GpuSkinningFloat4PackingMatchesCpuDeformation)
{
    Skeleton skeleton = MakeTestSkeleton({ "A", "B" }, { -1, -1 }, {});
    const Vector4 rot90Y = QuaternionFromAxisAngle(Vector3::UnitY(), 0.5f * kPi);
    std::vector<Matrix4x4> skinning = {
        Matrix4x4::Identity(),
        BoneTransform{ {}, rot90Y, Vector3::One() }.ToMatrix()
    };

    std::vector<Vertex> vertices(1);
    vertices[0].Position = { 1.0f, 2.0f, 3.0f };
    vertices[0].Normal = { 0.0f, 1.0f, 0.0f };
    vertices[0].UV = { 0.25f, 0.75f };
    vertices[0].Tangent = { 1.0f, 0.0f, 0.0f, -1.0f };
    vertices[0].Color = { 0.2f, 0.4f, 0.6f, 0.8f };
    std::vector<SkinVertexWeights> weights(1);
    weights[0].JointIndices = { 1, 0, 2, 0 }; // joint 2 is out of range
    weights[0].Weights = { 0.5f, 0.5f, 0.25f, 0.0f };

    std::vector<Vertex> cpuResult;
    ASSERT_TRUE(DeformVertexBuffer(vertices, weights, skinning, cpuResult));

    std::vector<GpuFloat4> rest(4), gpuWeights(2), bones(8), out(4);
    const Vertex& v = vertices[0];
    rest[0] = { v.Position.X, v.Position.Y, v.Position.Z, v.Normal.X };
    rest[1] = { v.Normal.Y, v.Normal.Z, v.UV.X, v.UV.Y };
    rest[2] = { v.Tangent.X, v.Tangent.Y, v.Tangent.Z, v.Tangent.W };
    rest[3] = { v.Color.X, v.Color.Y, v.Color.Z, v.Color.W };
    gpuWeights[0] = {
        JointAsFloat(weights[0].JointIndices[0]), JointAsFloat(weights[0].JointIndices[1]),
        JointAsFloat(weights[0].JointIndices[2]), JointAsFloat(weights[0].JointIndices[3])
    };
    gpuWeights[1] = { weights[0].Weights[0], weights[0].Weights[1],
                      weights[0].Weights[2], weights[0].Weights[3] };
    for (uint32_t b = 0; b < 2u; ++b)
    {
        std::memcpy(&bones[b * 4u], skinning[b].Data(), 16u * sizeof(float));
    }
    SimulateSkinShader(rest, gpuWeights, bones, 0u, 0u, 1u, 2u, out);

    EXPECT_NEAR(out[0].X, cpuResult[0].Position.X, 1e-4f);
    EXPECT_NEAR(out[0].Y, cpuResult[0].Position.Y, 1e-4f);
    EXPECT_NEAR(out[0].Z, cpuResult[0].Position.Z, 1e-4f);
    EXPECT_NEAR(out[0].W, cpuResult[0].Normal.X, 1e-4f);
    EXPECT_NEAR(out[1].X, cpuResult[0].Normal.Y, 1e-4f);
    EXPECT_NEAR(out[1].Y, cpuResult[0].Normal.Z, 1e-4f);
    EXPECT_NEAR(out[1].Z, cpuResult[0].UV.X, 1e-6f);
    EXPECT_NEAR(out[1].W, cpuResult[0].UV.Y, 1e-6f);
    EXPECT_NEAR(out[2].X, cpuResult[0].Tangent.X, 1e-4f);
    EXPECT_NEAR(out[2].Y, cpuResult[0].Tangent.Y, 1e-4f);
    EXPECT_NEAR(out[2].Z, cpuResult[0].Tangent.Z, 1e-4f);
    EXPECT_NEAR(out[2].W, cpuResult[0].Tangent.W, 1e-6f);
    EXPECT_NEAR(out[3].Z, cpuResult[0].Color.Z, 1e-6f);
}

TEST(Stage12AnimationTests, FiftyCharactersGpuPathReducesCpuSkinningWork)
{
    constexpr uint32_t kCharacters = 50u;
    constexpr uint32_t kVertsPerCharacter = 192u;
    constexpr uint32_t kBonesPerCharacter = 8u;
    constexpr uint32_t kIterations = 6u;

    Skeleton skeleton;
    {
        std::vector<Bone> bones;
        for (uint32_t b = 0; b < kBonesPerCharacter; ++b)
        {
            Bone bone;
            bone.Name = "B" + std::to_string(b);
            bones.push_back(std::move(bone));
        }
        ASSERT_TRUE(skeleton.Initialize(std::move(bones)));
    }
    const std::vector<BoneTransform> pose = skeleton.GetRestPose();
    std::vector<Vertex> rest(kVertsPerCharacter);
    std::vector<SkinVertexWeights> weights(kVertsPerCharacter);
    for (uint32_t v = 0; v < kVertsPerCharacter; ++v)
    {
        rest[v].Position = { static_cast<float>(v) * 0.01f, 1.0f, 0.0f };
        rest[v].Normal = Vector3::UnitY();
        rest[v].Tangent = { 1.0f, 0.0f, 0.0f, 1.0f };
        weights[v].JointIndices = { v % kBonesPerCharacter, (v + 1u) % kBonesPerCharacter, 0, 0 };
        weights[v].Weights = { 0.6f, 0.4f, 0.0f, 0.0f };
    }

    std::vector<Matrix4x4> skinning;
    ASSERT_TRUE(skeleton.ComputeSkinningMatrices(pose, skinning));

    double cpuDeformMs = 0.0;
    double gpuPoseOnlyMs = 0.0;
    std::vector<Vertex> deformed;
    for (uint32_t iter = 0; iter < kIterations; ++iter)
    {
        const auto cpuStart = std::chrono::steady_clock::now();
        for (uint32_t c = 0; c < kCharacters; ++c)
        {
            ASSERT_TRUE(DeformVertexBuffer(rest, weights, skinning, deformed));
        }
        cpuDeformMs += std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - cpuStart).count();

        const auto gpuStart = std::chrono::steady_clock::now();
        for (uint32_t c = 0; c < kCharacters; ++c)
        {
            std::vector<Matrix4x4> matrices;
            ASSERT_TRUE(skeleton.ComputeSkinningMatrices(pose, matrices));
        }
        gpuPoseOnlyMs += std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - gpuStart).count();
    }
    cpuDeformMs /= kIterations;
    gpuPoseOnlyMs /= kIterations;
    EXPECT_GT(cpuDeformMs, 0.0);
    EXPECT_LT(gpuPoseOnlyMs, cpuDeformMs);
}

TEST(Stage12AnimationTests, IntegratedGraphProducesValidPoseAndRootMotion)
{
    Skeleton skeleton = MakeTestSkeleton(
        { "Root", "Upper", "Lower", "End" }, { -1, 0, 1, 2 },
        { {}, { 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f } });
    auto walk = MakeConstantClip("Walk", "Root", { 0.0f, 0.0f, 0.0f });
    auto sprint = std::make_shared<AnimationClip>();
    sprint->Name = "Sprint";
    sprint->Duration = 2.0f;
    sprint->Loop = true;
    AnimationTrack sprintTrack;
    sprintTrack.BoneName = "Root";
    sprintTrack.Translations.push_back({ 0.0f, { 0.0f, 0.0f, 0.0f } });
    sprintTrack.Translations.push_back({ 2.0f, { 0.0f, 0.0f, 6.0f } });
    sprint->Tracks.push_back(std::move(sprintTrack));

    AnimationStateMachine machine;
    const uint32_t walkId = machine.AddState({ 0, "Walk", walk });
    machine.AddState({ 0, "Sprint", sprint });
    StateTransition t{};
    t.FromState = walkId; t.ToState = 1;
    t.Conditions.push_back({ "Sprint", ParameterConditionOp::Greater, 0.5f });
    ASSERT_TRUE(machine.AddTransition(t));
    machine.SetParameter("Sprint", 1.0f);

    BlendTree aimTree;
    aimTree.SetType(BlendTreeType::OneD);
    aimTree.SetParameterNames("Aim");
    ASSERT_TRUE(aimTree.AddNode({ "Down", MakeConstantClip("Down", "Root", { 0.0f, 0.0f, 0.0f }), 0.0f }));
    ASSERT_TRUE(aimTree.AddNode({ "Up", MakeConstantClip("Up", "Root", { 0.0f, 0.5f, 0.0f }), 1.0f }));
    AnimationParameters aimParams;
    aimParams.Set("Aim", 0.5f);

    AnimationLayer additive;
    additive.Name = "AimOffset";
    additive.BlendMode = LayerBlendMode::Additive;
    additive.Mask = BoneMask::Uniform(4, 1.0f);
    AnimationLayerStack layers;
    ASSERT_TRUE(layers.AddLayer(additive));

    RootMotionExtractor rootExtractor;
    RootMotionFlags rootFlags;
    rootFlags.TranslationY = true;
    ASSERT_TRUE(rootExtractor.Configure("Root", rootFlags));
    RootMotionController rootMotion;
    rootMotion.Configure(rootFlags);
    rootMotion.SetExtractor(rootExtractor);

    AnimationPose pose;
    std::vector<Matrix4x4> skinning;
    AnimationPose previous;
    previous.Bones = skeleton.GetRestPose();
    for (uint32_t frame = 0; frame < 4; ++frame)
    {
        ASSERT_TRUE(machine.Tick(0.1f, skeleton, pose, &skinning));
        AnimationPose additivePose;
        ASSERT_TRUE(aimTree.EvaluateAt(0.0f, aimParams, skeleton, additivePose));
        ASSERT_TRUE(layers.SetLayerPose("AimOffset", additivePose));
        ASSERT_TRUE(layers.Composite(pose, skeleton, pose));

        TwoBoneIKPoseConfig ik;
        ik.UpperBone = 1; ik.LowerBone = 2; ik.EndBone = 3;
        ik.TargetLocal = { 0.5f, 2.0f, 0.0f };
        ik.PoleLocal = { 0.0f, 0.0f, -1.0f };
        TwoBoneIKResult ikResult;
        ASSERT_TRUE(ApplyTwoBoneIKToPose(skeleton, pose, ik, &ikResult));
        ASSERT_TRUE(skeleton.ComputeSkinningMatrices(pose.Bones, skinning));
        ASSERT_TRUE(rootMotion.Update(0.1f, skeleton, previous, pose));
        previous = pose;
    }
    EXPECT_EQ(machine.GetCurrentStateId(), 1u);
    // 4 frames x 0.1 s of a 3.0 m/s forward clip, plus the constant 0.25 m
    // additive aim offset applied on the first frame only.
    EXPECT_NEAR(rootMotion.GetPosition().Z, 1.2f, 1e-3f);
    EXPECT_NEAR(rootMotion.GetPosition().Y, 0.25f, 1e-3f);
    ASSERT_EQ(skinning.size(), skeleton.GetBoneCount());
    for (const Matrix4x4& m : skinning)
    {
        for (uint32_t e = 0; e < 16; ++e)
        {
            EXPECT_TRUE(std::isfinite(m[e]));
        }
    }
}
