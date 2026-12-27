#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "Animation/AnimationClip.h"
#include "Animation/AnimationController.h"
#include "Animation/Skeleton.h"
#include "Animation/Skinning.h"
#include "Renderer/Geometry/Mesh.h"
#include "Resource/Asset/AssetTypes.h"
#include "Resource/Import/GLTFImporter.h"

namespace
{

using namespace Aether::Animation;
using namespace Aether::Resource;

std::filesystem::path FindContentRoot()
{
    const std::vector<std::filesystem::path> candidates = {
        std::filesystem::current_path(),
        std::filesystem::current_path().parent_path(),
        std::filesystem::current_path().parent_path().parent_path(),
        std::filesystem::current_path().parent_path().parent_path().parent_path()
    };
    for (const auto& candidate : candidates)
    {
        if (std::filesystem::exists(candidate / "Content/Models/AnimatedBanner.gltf"))
        {
            return candidate;
        }
    }
    return {};
}

} // namespace

TEST(Stage8AnimationImportTests, AnimatedBannerGltfImportsSkeletonSkinAndClips)
{
    const std::filesystem::path root = FindContentRoot();
    ASSERT_FALSE(root.empty());
    auto imported = GLTFImporter::ImportFile(
        (root / "Content/Models/AnimatedBanner.gltf").string());
    ASSERT_NE(imported, nullptr);

    ASSERT_EQ(imported->Skeletons.size(), 1u);
    const auto& skeletonData = imported->Skeletons[0];
    ASSERT_EQ(skeletonData.BoneNames.size(), 2u);
    EXPECT_EQ(skeletonData.BoneParentIndices[1], 0);
    EXPECT_EQ(skeletonData.InverseBindPoses.size(), 2u);

    ASSERT_EQ(imported->MeshSkins.size(), 1u);
    const auto& skin = imported->MeshSkins[0];
    ASSERT_GE(skin.MeshIndex, 0);
    ASSERT_LT(static_cast<std::size_t>(skin.MeshIndex), imported->Meshes.size());
    ASSERT_EQ(skin.VertexWeights.size(), imported->Meshes[skin.MeshIndex].Vertices.size());
    for (const auto& w : skin.VertexWeights)
    {
        const float total = w.Weights[0] + w.Weights[1] + w.Weights[2] + w.Weights[3];
        EXPECT_NEAR(total, 1.0f, 1e-3f);
    }

    ASSERT_EQ(imported->Animations.size(), 2u);
    EXPECT_EQ(imported->Animations[0].Name, "Calm");
    EXPECT_EQ(imported->Animations[1].Name, "Breeze");
    EXPECT_NEAR(imported->Animations[0].Duration, 1.5f, 1e-3f);
    EXPECT_NEAR(imported->Animations[1].Duration, 1.0f, 1e-3f);
    for (const auto& clip : imported->Animations)
    {
        ASSERT_EQ(clip.Tracks.size(), 2u);
        for (const auto& track : clip.Tracks)
        {
            EXPECT_FALSE(track.Rotations.empty());
        }
    }
}

TEST(Stage8AnimationImportTests, ImportedBannerSkeletonClipsDeformCloth)
{
    const std::filesystem::path root = FindContentRoot();
    ASSERT_FALSE(root.empty());
    auto imported = GLTFImporter::ImportFile(
        (root / "Content/Models/AnimatedBanner.gltf").string());
    ASSERT_NE(imported, nullptr);
    ASSERT_FALSE(imported->Skeletons.empty());
    ASSERT_FALSE(imported->Animations.empty());

    std::vector<Bone> bones;
    const auto& source = imported->Skeletons[0];
    for (std::size_t i = 0; i < source.BoneNames.size(); ++i)
    {
        Bone bone;
        bone.Name = source.BoneNames[i];
        bone.ParentIndex = source.BoneParentIndices[i];
        bone.RestTranslation = source.RestTranslations[i];
        bone.RestRotation = source.RestRotations[i];
        bone.RestScale = source.RestScales[i];
        bone.InverseBindPose = source.InverseBindPoses[i];
        bones.push_back(std::move(bone));
    }
    Skeleton skeleton;
    ASSERT_TRUE(skeleton.Initialize(std::move(bones)));

    auto clip = std::make_shared<AnimationClip>();
    clip->Duration = imported->Animations[1].Duration;
    clip->Loop = true;
    for (const auto& trackSource : imported->Animations[1].Tracks)
    {
        AnimationTrack track;
        track.BoneName = trackSource.NodeName;
        for (const auto& key : trackSource.Rotations)
        {
            track.Rotations.push_back({ key.Time, key.Value });
        }
        clip->Tracks.push_back(std::move(track));
    }
    AnimationController controller;
    controller.SetClips({ clip });
    AnimationPose pose;
    std::vector<Aether::Math::Matrix4x4> skinning;
    ASSERT_TRUE(controller.Update(0.1f, skeleton, pose, &skinning));

    const auto& skin = imported->MeshSkins[0];
    std::vector<Aether::Renderer::Vertex> vertices;
    vertices.reserve(skin.VertexWeights.size());
    for (const auto& v : imported->Meshes[skin.MeshIndex].Vertices)
    {
        Aether::Renderer::Vertex vertex;
        vertex.Position = v.Position;
        vertex.Normal = v.Normal;
        vertex.UV = v.TexCoord;
        vertex.Tangent = { v.Tangent.X, v.Tangent.Y, v.Tangent.Z, 1.0f };
        vertices.push_back(vertex);
    }
    std::vector<SkinVertexWeights> weights;
    for (const auto& w : skin.VertexWeights)
    {
        SkinVertexWeights converted;
        converted.JointIndices = w.JointIndices;
        converted.Weights = w.Weights;
        weights.push_back(converted);
    }
    const std::size_t rootVertex = 0;
    const std::size_t tipVertex = (vertices.size() / 4) * 4 - 1;
    const Aether::Math::Vector3 rootRest = vertices[rootVertex].Position;
    const Aether::Math::Vector3 tipRest = vertices[tipVertex].Position;
    ASSERT_TRUE(DeformVertices(vertices, weights, skinning));
    EXPECT_NEAR(vertices[rootVertex].Position.Z, rootRest.Z, 0.05f);
    EXPECT_GT(std::fabs(vertices[tipVertex].Position.Z - tipRest.Z), 0.05f);
}
