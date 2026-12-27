#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "Resource/Asset/AssetTypes.h"
#include "Resource/Import/GLTFImporter.h"
#include "Resource/Import/TextureImporter.h"

namespace
{

using namespace Aether::Resource;

std::filesystem::path FindManorRoot()
{
    const std::vector<std::filesystem::path> candidates = {
        std::filesystem::current_path(),
        std::filesystem::current_path().parent_path(),
        std::filesystem::current_path().parent_path().parent_path(),
        std::filesystem::current_path().parent_path().parent_path().parent_path()
    };
    for (const auto& candidate : candidates)
    {
        if (std::filesystem::exists(candidate / "Content/Models/ManorEstate.gltf"))
        {
            return candidate;
        }
    }
    return {};
}

} // namespace

TEST(GLTFManorImportTests, ExternalGlTFLoadsMeshesMaterialsAndHierarchy)
{
    const std::filesystem::path root = FindManorRoot();
    ASSERT_FALSE(root.empty());

    auto imported = GLTFImporter::ImportFile(
        (root / "Content/Models/ManorEstate.gltf").string());
    ASSERT_NE(imported, nullptr);

    EXPECT_EQ(imported->Meshes.size(), 9u);
    uint32_t vertexCount = 0;
    uint32_t triangleCount = 0;
    for (const auto& mesh : imported->Meshes)
    {
        vertexCount += static_cast<uint32_t>(mesh.Vertices.size());
        triangleCount += static_cast<uint32_t>(mesh.Indices.size() / 3);
        ASSERT_EQ(mesh.Submeshes.size(), 1u);
        EXPECT_EQ(mesh.Submeshes[0].IndexCount, mesh.Indices.size());
    }
    // Assimp's JoinIdenticalVertices deduplicates some vertices; triangle
    // count and geometry coverage must remain exact.
    EXPECT_EQ(triangleCount, 6640u);
    EXPECT_GE(vertexCount, 10000u);

    uint32_t texturedMaterials = 0;
    for (const auto& material : imported->Materials)
    {
        if (material.BaseColorTexturePath.empty()) continue;
        ++texturedMaterials;
        EXPECT_EQ(material.BaseColorTexturePath.rfind("..", 0), 0u);
    }
    EXPECT_EQ(texturedMaterials, 9u);

    EXPECT_EQ(imported->Nodes.size(), 12u);
    int32_t rootIndex = -1;
    uint32_t meshNodes = 0;
    for (uint32_t i = 0; i < imported->Nodes.size(); ++i)
    {
        const auto& node = imported->Nodes[i];
        if (node.Name == "ManorEstate")
        {
            rootIndex = static_cast<int32_t>(i);
            EXPECT_EQ(node.ParentIndex, -1);
        }
        if (node.MeshIndex >= 0) ++meshNodes;
    }
    EXPECT_GE(rootIndex, 0);
    EXPECT_EQ(meshNodes, 9u);
}

TEST(GLTFManorImportTests, EmbeddedGLBTexturesAreExtractedAndDecodable)
{
    const std::filesystem::path root = FindManorRoot();
    ASSERT_FALSE(root.empty());

    auto imported = GLTFImporter::ImportFile(
        (root / "Content/Models/ManorEstate.glb").string());
    ASSERT_NE(imported, nullptr);
    EXPECT_EQ(imported->Meshes.size(), 9u);
    ASSERT_EQ(imported->Textures.size(), 12u);

    for (const auto& texture : imported->Textures)
    {
        EXPECT_EQ(texture.Name.rfind("embedded://", 0), 0u);
        EXPECT_EQ(texture.Extension, ".png");
        ASSERT_GE(texture.EncodedBytes.size(), 24u);
        EXPECT_EQ(texture.EncodedBytes[0], 0x89);
        EXPECT_EQ(texture.EncodedBytes[1], 0x50);
        EXPECT_EQ(texture.EncodedBytes[2], 0x4E);
        EXPECT_EQ(texture.EncodedBytes[3], 0x47);
    }

    uint32_t texturedMaterials = 0;
    for (const auto& material : imported->Materials)
    {
        if (material.BaseColorTexturePath.empty()) continue;
        ++texturedMaterials;
        EXPECT_EQ(material.BaseColorTexturePath.rfind("embedded://", 0), 0u);
    }
    EXPECT_EQ(texturedMaterials, 9u);

    // Decode one embedded PNG through the normal texture import path.
    const auto& first = imported->Textures.front();
    auto decoded = TextureImporter::ImportFromMemory(
        first.EncodedBytes.data(), first.EncodedBytes.size(), first.Extension);
    ASSERT_NE(decoded, nullptr);
    EXPECT_EQ(decoded->Width, 256u);
    EXPECT_EQ(decoded->Height, 256u);
    EXPECT_EQ(decoded->RGBA.size(), 256u * 256u * 4u);
}
