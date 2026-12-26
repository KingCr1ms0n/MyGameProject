#include "Resource/Import/GLTFImporter.h"

#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

#include <array>
#include <cstdint>
#include <string>

#include "Core/Logging/Log.h"

namespace Aether::Resource
{

namespace
{

constexpr unsigned int kImportFlags =
    aiProcess_Triangulate |
    aiProcess_GenSmoothNormals |
    aiProcess_CalcTangentSpace |
    aiProcess_JoinIdenticalVertices |
    aiProcess_ConvertToLeftHanded;

Math::Vector3 FromAi(const aiVector3D& v) noexcept
{
    return { v.x, v.y, v.z };
}

Math::Vector3 FromAiColor(const aiColor3D& c) noexcept
{
    return { c.r, c.g, c.b };
}

Math::Matrix4x4 FromAiMatrix(const aiMatrix4x4& m) noexcept
{
    // Assimp matrices are column-major for column vectors; the engine uses
    // row-major matrices for row vectors (v' = v * M), so transpose.
    return Math::Matrix4x4(std::array<float, 16>{
        m.a1, m.b1, m.c1, m.d1,
        m.a2, m.b2, m.c2, m.d2,
        m.a3, m.b3, m.c3, m.d3,
        m.a4, m.b4, m.c4, m.d4
    });
}

std::string ResolveTexturePath(const aiMaterial* material, aiTextureType type)
{
    if (material->GetTextureCount(type) == 0)
    {
        return {};
    }
    aiString path;
    if (material->GetTexture(type, 0, &path) == AI_SUCCESS)
    {
        return path.C_Str();
    }
    return {};
}

void ConvertMaterial(const aiMaterial* source, ImportedMaterialData& dest)
{
    if (!source) return;
    aiString name;
    if (source->Get(AI_MATKEY_NAME, name) == AI_SUCCESS)
    {
        dest.Name = name.C_Str();
    }
    aiColor4D baseColor(0.8f, 0.8f, 0.8f, 1.0f);
    source->Get(AI_MATKEY_BASE_COLOR, baseColor);
    dest.BaseColorFactor = { baseColor.r, baseColor.g, baseColor.b, baseColor.a };

    float metallic = 0.0f;
    float roughness = 0.5f;
    if (source->Get(AI_MATKEY_METALLIC_FACTOR, metallic) == AI_SUCCESS)
    {
        dest.MetallicFactor = metallic;
    }
    if (source->Get(AI_MATKEY_ROUGHNESS_FACTOR, roughness) == AI_SUCCESS)
    {
        dest.RoughnessFactor = roughness;
    }
    aiColor3D emissive(0.0f, 0.0f, 0.0f);
    if (source->Get(AI_MATKEY_EMISSIVE_INTENSITY, emissive) == AI_SUCCESS ||
        source->Get(AI_MATKEY_COLOR_EMISSIVE, emissive) == AI_SUCCESS)
    {
        dest.EmissiveFactor = FromAiColor(emissive);
    }
    int doubleSided = 0;
    if (source->Get(AI_MATKEY_TWOSIDED, doubleSided) == AI_SUCCESS)
    {
        dest.DoubleSided = doubleSided != 0;
    }
    dest.BaseColorTexturePath = ResolveTexturePath(source, aiTextureType_BASE_COLOR);
    dest.NormalTexturePath = ResolveTexturePath(source, aiTextureType_NORMAL_CAMERA);
    dest.MetallicRoughnessTexturePath = ResolveTexturePath(source, aiTextureType_METALNESS);
}

std::shared_ptr<ImportedSceneData> ConvertScene(const aiScene* scene)
{
    if (!scene || !scene->mRootNode)
    {
        return nullptr;
    }
    auto result = std::make_shared<ImportedSceneData>();
    result->Name = scene->mRootNode->mName.C_Str();

    result->Materials.resize(scene->mNumMaterials);
    for (uint32_t i = 0; i < scene->mNumMaterials; ++i)
    {
        ConvertMaterial(scene->mMaterials[i], result->Materials[i]);
    }

    result->Meshes.resize(scene->mNumMeshes);
    for (uint32_t m = 0; m < scene->mNumMeshes; ++m)
    {
        const aiMesh* mesh = scene->mMeshes[m];
        ImportedMeshData& dest = result->Meshes[m];
        dest.Name = mesh->mName.C_Str();
        dest.Vertices.reserve(mesh->mNumVertices);
        for (uint32_t v = 0; v < mesh->mNumVertices; ++v)
        {
            ImportedVertex vertex{};
            vertex.Position = FromAi(mesh->mVertices[v]);
            if (mesh->HasNormals())
            {
                vertex.Normal = FromAi(mesh->mNormals[v]);
            }
            if (mesh->HasTangentsAndBitangents())
            {
                vertex.Tangent = FromAi(mesh->mTangents[v]);
            }
            if (mesh->HasTextureCoords(0))
            {
                const aiVector3D& uv = mesh->mTextureCoords[0][v];
                vertex.TexCoord = { uv.x, uv.y };
            }
            dest.Vertices.push_back(vertex);
        }
        for (uint32_t f = 0; f < mesh->mNumFaces; ++f)
        {
            const aiFace& face = mesh->mFaces[f];
            for (uint32_t i = 0; i < face.mNumIndices; ++i)
            {
                dest.Indices.push_back(face.mIndices[i]);
            }
        }

        // Assimp splits a glTF primitive per material; one submesh per aiMesh.
        ImportedSubmesh submesh;
        submesh.FirstIndex = 0;
        submesh.IndexCount = static_cast<uint32_t>(dest.Indices.size());
        submesh.MaterialIndex = mesh->mMaterialIndex;
        submesh.Name = dest.Name;
        dest.Submeshes.push_back(submesh);
    }

    // Flatten the node hierarchy into parent-indexed nodes.
    struct NodeWorkItem { const aiNode* Node; int32_t ParentIndex; };
    std::vector<NodeWorkItem> work;
    work.push_back({ scene->mRootNode, -1 });
    while (!work.empty())
    {
        const NodeWorkItem item = work.back();
        work.pop_back();
        const int32_t nodeIndex = static_cast<int32_t>(result->Nodes.size());
        ImportedNode node;
        node.Name = item.Node->mName.C_Str();
        node.ParentIndex = item.ParentIndex;
        node.UseCustomLocalMatrix = true;
        node.LocalMatrix = FromAiMatrix(item.Node->mTransformation);
        aiVector3D position, scaling;
        aiQuaternion rotation;
        item.Node->mTransformation.Decompose(scaling, rotation, position);
        node.Scale = FromAi(scaling);
        node.Translation = FromAi(position);

        if (item.Node->mNumMeshes > 0)
        {
            node.MeshIndex = static_cast<int32_t>(item.Node->mMeshes[0]);
        }
        result->Nodes.push_back(node);
        for (uint32_t c = item.Node->mNumChildren; c-- > 0;)
        {
            work.push_back({ item.Node->mChildren[c], nodeIndex });
        }
    }
    return result;
}

} // namespace

std::shared_ptr<ImportedSceneData> GLTFImporter::ImportFile(std::string_view filePath)
{
    Assimp::Importer importer;
    const aiScene* scene = importer.ReadFile(std::string(filePath), kImportFlags);
    if (!scene)
    {
        AETHER_LOG_ERROR("Resource", "Assimp failed to import '",
            std::string(filePath), "': ", importer.GetErrorString());
        return nullptr;
    }
    return ConvertScene(scene);
}

std::shared_ptr<ImportedSceneData> GLTFImporter::ImportFromMemory(
    std::string_view data, std::string_view hintExtension)
{
    Assimp::Importer importer;
    const aiScene* scene = importer.ReadFileFromMemory(
        data.data(), data.size(), kImportFlags, std::string(hintExtension).c_str());
    if (!scene)
    {
        AETHER_LOG_ERROR("Resource", "Assimp failed to import memory buffer: ",
            importer.GetErrorString());
        return nullptr;
    }
    return ConvertScene(scene);
}

} // namespace Aether::Resource
