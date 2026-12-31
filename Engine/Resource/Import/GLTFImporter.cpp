#include "Resource/Import/GLTFImporter.h"

#include <assimp/GltfMaterial.h>
#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <unordered_map>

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

Math::Vector4 FromAiQuaternion(const aiQuaternion& q) noexcept
{
    return { q.x, q.y, q.z, q.w };
}

uint32_t ComputeNodeDepth(const aiNode& node) noexcept
{
    uint32_t depth = 0;
    for (const aiNode* parent = node.mParent; parent != nullptr; parent = parent->mParent)
    {
        ++depth;
    }
    return depth;
}

// Resolves a glTF texture by probing the canonical aiTextureType first and
// then known Assimp compatibility aliases. Any fallback is logged so that a
// glTF texture property is never silently dropped by an Assimp mapping quirk.
std::string ResolveTexturePath(
    const aiMaterial* material, aiTextureType type, std::string_view sceneName)
{
    if (material->GetTextureCount(type) == 0)
    {
        return {};
    }
    aiString path;
    if (material->GetTexture(type, 0, &path) == AI_SUCCESS)
    {
        const std::string raw = path.C_Str();
        // Assimp addresses embedded textures (GLB / data URI) as "*<index>".
        if (raw.size() >= 2 && raw[0] == '*')
        {
            return "embedded://" + std::string(sceneName) + "/" + raw.substr(1);
        }
        return raw;
    }
    return {};
}

std::string ResolveTexturePathWithAliases(
    const aiMaterial* material,
    std::initializer_list<aiTextureType> types,
    std::string_view sceneName,
    std::string_view propertyName)
{
    for (aiTextureType type : types)
    {
        const std::string resolved = ResolveTexturePath(material, type, sceneName);
        if (!resolved.empty())
        {
            return resolved;
        }
    }
    AETHER_LOG_TRACE("Resource", "glTF material '", propertyName,
        "' is absent (no compatible Assimp texture slot)");
    return {};
}

std::string ToUpperAscii(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(),
        [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return value;
}

std::string DetectImageExtension(const uint8_t* bytes, std::size_t size) noexcept
{
    if (size >= 8 && bytes[0] == 0x89 && bytes[1] == 0x50 &&
        bytes[2] == 0x4E && bytes[3] == 0x47)
    {
        return ".png";
    }
    if (size >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF)
    {
        return ".jpg";
    }
    if (size >= 4 && bytes[0] == 'D' && bytes[1] == 'D' && bytes[2] == 'S' && bytes[3] == ' ')
    {
        return ".dds";
    }
    return ".png";
}

void ConvertEmbeddedTextures(const aiScene* scene, ImportedSceneData& result)
{
    result.Textures.resize(scene->mNumTextures);
    for (uint32_t i = 0; i < scene->mNumTextures; ++i)
    {
        const aiTexture* source = scene->mTextures[i];
        ImportedTextureData& dest = result.Textures[i];
        dest.Name = "embedded://" + result.Name + "/" + std::to_string(i);
        dest.SourceFormat = "Embedded";
        if (!source || !source->pcData)
        {
            continue;
        }
        if (source->mHeight == 0)
        {
            // Compressed image bytes (PNG/JPEG/etc.) stored inside the GLB.
            const std::size_t byteCount = source->mWidth;
            const auto* bytes = reinterpret_cast<const uint8_t*>(source->pcData);
            dest.EncodedBytes.assign(bytes, bytes + byteCount);
            dest.Extension = DetectImageExtension(bytes, byteCount);
        }
        else
        {
            // Uncompressed BGRA8 pixels (aiTexture::mHeight is the row count).
            dest.Width = source->mWidth;
            dest.Height = source->mHeight;
            dest.RGBA.resize(static_cast<std::size_t>(dest.Width) * dest.Height * 4);
            const auto* pixels = reinterpret_cast<const uint8_t*>(source->pcData);
            for (std::size_t p = 0; p < dest.RGBA.size() / 4; ++p)
            {
                dest.RGBA[p * 4 + 0] = pixels[p * 4 + 2];
                dest.RGBA[p * 4 + 1] = pixels[p * 4 + 1];
                dest.RGBA[p * 4 + 2] = pixels[p * 4 + 0];
                dest.RGBA[p * 4 + 3] = pixels[p * 4 + 3];
            }
            dest.SourceFormat = "RGBA8_UNORM";
        }
    }
}

void ConvertMaterial(
    const aiMaterial* source, ImportedMaterialData& dest, std::string_view sceneName)
{
    if (!source) return;
    aiString name;
    if (source->Get(AI_MATKEY_NAME, name) == AI_SUCCESS)
    {
        dest.Name = name.C_Str();
    }
    aiColor4D baseColor(0.8f, 0.8f, 0.8f, 1.0f);
    if (source->Get(AI_MATKEY_BASE_COLOR, baseColor) != AI_SUCCESS)
    {
        aiColor4D diffuse(0.8f, 0.8f, 0.8f, 1.0f);
        if (source->Get(AI_MATKEY_COLOR_DIFFUSE, diffuse) == AI_SUCCESS)
        {
            baseColor = diffuse;
        }
    }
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
    // glTF emissiveFactor is stored in AI_MATKEY_COLOR_EMISSIVE; KHR extension
    // intensity (when present) is a scalar multiplier, not a color triple.
    aiColor3D emissive(0.0f, 0.0f, 0.0f);
    if (source->Get(AI_MATKEY_COLOR_EMISSIVE, emissive) == AI_SUCCESS)
    {
        float emissiveIntensity = 1.0f;
        if (source->Get(AI_MATKEY_EMISSIVE_INTENSITY, emissiveIntensity) == AI_SUCCESS)
        {
            dest.EmissiveIntensity = emissiveIntensity;
        }
        const Math::Vector3 color = FromAiColor(emissive);
        dest.EmissiveFactor = color * dest.EmissiveIntensity;
    }
    int doubleSided = 0;
    if (source->Get(AI_MATKEY_TWOSIDED, doubleSided) == AI_SUCCESS)
    {
        dest.DoubleSided = doubleSided != 0;
    }

    aiString alphaMode;
    if (source->Get(AI_MATKEY_GLTF_ALPHAMODE, alphaMode) == AI_SUCCESS)
    {
        const std::string mode = ToUpperAscii(alphaMode.C_Str());
        if (mode == "MASK") dest.AlphaMode = MaterialAlphaMode::Mask;
        else if (mode == "BLEND") dest.AlphaMode = MaterialAlphaMode::Blend;
        else dest.AlphaMode = MaterialAlphaMode::Opaque;
    }
    source->Get(AI_MATKEY_GLTF_ALPHACUTOFF, dest.AlphaCutoff);

    aiUVTransform transform;
    if (source->Get(AI_MATKEY_UVTRANSFORM(aiTextureType_BASE_COLOR, 0), transform) ==
            AI_SUCCESS ||
        source->Get(AI_MATKEY_UVTRANSFORM(aiTextureType_DIFFUSE, 0), transform) ==
            AI_SUCCESS)
    {
        dest.UVTransform = {
            transform.mTranslation.x, transform.mTranslation.y,
            transform.mScaling.x, transform.mScaling.y };
        dest.UVRotation = transform.mRotation;
        dest.HasUVTransform = true;
    }

    // Assimp's glTF2 loader maps:
    //   baseColorTexture        -> aiTextureType_BASE_COLOR (and DIFFUSE)
    //   normalTexture           -> aiTextureType_NORMALS (NOT NORMAL_CAMERA)
    //   metallicRoughnessTexture-> aiTextureType_METALNESS (and DIFFUSE_ROUGHNESS)
    //   occlusionTexture        -> aiTextureType_LIGHTMAP (NOT AMBIENT_OCCLUSION)
    //   emissiveTexture         -> aiTextureType_EMISSIVE
    // Probe every alias explicitly so no channel is silently lost.
    dest.BaseColorTexturePath = ResolveTexturePathWithAliases(
        source, { aiTextureType_BASE_COLOR, aiTextureType_DIFFUSE },
        sceneName, "baseColorTexture");
    dest.NormalTexturePath = ResolveTexturePathWithAliases(
        source, { aiTextureType_NORMALS, aiTextureType_NORMAL_CAMERA },
        sceneName, "normalTexture");
    dest.MetallicRoughnessTexturePath = ResolveTexturePathWithAliases(
        source, { aiTextureType_METALNESS, aiTextureType_DIFFUSE_ROUGHNESS },
        sceneName, "metallicRoughnessTexture");
    dest.OcclusionTexturePath = ResolveTexturePathWithAliases(
        source, { aiTextureType_AMBIENT_OCCLUSION, aiTextureType_LIGHTMAP },
        sceneName, "occlusionTexture");
    dest.EmissiveTexturePath = ResolveTexturePathWithAliases(
        source, { aiTextureType_EMISSIVE, aiTextureType_EMISSION_COLOR },
        sceneName, "emissiveTexture");

    // glTF occlusionTexture strength is attached to its texture slot by Assimp.
    source->Get("$tex.file.strength", aiTextureType_LIGHTMAP, 0, dest.OcclusionStrength);
    source->Get(AI_MATKEY_GLTF_TEXTURE_SCALE(aiTextureType_NORMALS, 0), dest.NormalScale);
    if (dest.NormalScale <= 0.0f) dest.NormalScale = 1.0f;

    dest.CombinedORM = !dest.MetallicRoughnessTexturePath.empty() &&
                       dest.MetallicRoughnessTexturePath == dest.OcclusionTexturePath;
}

void ConvertSkinsAndAnimations(
    const aiScene* scene,
    ImportedSceneData& result,
    const std::unordered_map<std::string, const aiNode*>& nodeByName)
{
    for (uint32_t m = 0; m < scene->mNumMeshes; ++m)
    {
        const aiMesh* mesh = scene->mMeshes[m];
        if (!mesh->HasBones() || mesh->mNumBones == 0)
        {
            continue;
        }
        const int32_t skeletonIndex = static_cast<int32_t>(result.Skeletons.size());
        ImportedSkeletonData skeleton;
        skeleton.Name = result.Name + "_Skeleton" + std::to_string(skeletonIndex);

        std::unordered_map<std::string, const aiBone*> boneByName;
        for (uint32_t b = 0; b < mesh->mNumBones; ++b)
        {
            const aiBone* bone = mesh->mBones[b];
            boneByName.emplace(bone->mName.C_Str(), bone);
        }
        // Order bones parent-first so downstream matrix composition is direct.
        std::vector<const aiBone*> ordered;
        ordered.reserve(boneByName.size());
        for (const auto& [name, bone] : boneByName)
        {
            (void)name;
            ordered.push_back(bone);
        }
        std::unordered_map<std::string, int32_t> boneIndexByName;
        for (uint32_t i = 0; i < ordered.size(); ++i)
        {
            boneIndexByName.emplace(ordered[i]->mName.C_Str(), static_cast<int32_t>(i));
        }
        std::sort(ordered.begin(), ordered.end(), [&](const aiBone* a, const aiBone* b)
        {
            const auto* nodeA = nodeByName.find(a->mName.C_Str()) == nodeByName.end()
                ? nullptr : nodeByName.at(a->mName.C_Str());
            const auto* nodeB = nodeByName.find(b->mName.C_Str()) == nodeByName.end()
                ? nullptr : nodeByName.at(b->mName.C_Str());
            const int32_t depthA = nodeA ? static_cast<int32_t>(ComputeNodeDepth(*nodeA)) : 0;
            const int32_t depthB = nodeB ? static_cast<int32_t>(ComputeNodeDepth(*nodeB)) : 0;
            return depthA < depthB;
        });
        boneIndexByName.clear();
        for (uint32_t i = 0; i < ordered.size(); ++i)
        {
            boneIndexByName.emplace(ordered[i]->mName.C_Str(), static_cast<int32_t>(i));
        }

        skeleton.BoneNames.reserve(ordered.size());
        skeleton.BoneParentIndices.reserve(ordered.size());
        skeleton.InverseBindPoses.reserve(ordered.size());
        skeleton.RestTranslations.reserve(ordered.size());
        skeleton.RestRotations.reserve(ordered.size());
        skeleton.RestScales.reserve(ordered.size());
        for (const aiBone* bone : ordered)
        {
            const std::string name = bone->mName.C_Str();
            skeleton.BoneNames.push_back(name);
            skeleton.InverseBindPoses.push_back(FromAiMatrix(bone->mOffsetMatrix));

            int32_t parentIndex = -1;
            skeleton.RestTranslations.push_back({});
            skeleton.RestRotations.push_back({ 0.0f, 0.0f, 0.0f, 1.0f });
            skeleton.RestScales.push_back(Math::Vector3::One());
            const auto nodeIt = nodeByName.find(name);
            if (nodeIt != nodeByName.end())
            {
                const aiNode* node = nodeIt->second;
                if (node->mParent)
                {
                    const auto parentIt = boneIndexByName.find(node->mParent->mName.C_Str());
                    if (parentIt != boneIndexByName.end())
                    {
                        parentIndex = parentIt->second;
                    }
                }
                aiVector3D scaling, translation;
                aiQuaternion rotation;
                node->mTransformation.Decompose(scaling, rotation, translation);
                skeleton.RestTranslations.back() = FromAi(translation);
                skeleton.RestRotations.back() = FromAiQuaternion(rotation);
                skeleton.RestScales.back() = FromAi(scaling);
            }
            skeleton.BoneParentIndices.push_back(parentIndex);
        }

        ImportedMeshSkin skin;
        skin.MeshIndex = static_cast<int32_t>(m);
        skin.SkeletonIndex = skeletonIndex;
        skin.VertexWeights.resize(mesh->mNumVertices);
        for (uint32_t b = 0; b < mesh->mNumBones; ++b)
        {
            const aiBone* bone = mesh->mBones[b];
            const int32_t joint = boneIndexByName[bone->mName.C_Str()];
            for (uint32_t w = 0; w < bone->mNumWeights; ++w)
            {
                const aiVertexWeight& weight = bone->mWeights[w];
                if (weight.mVertexId >= skin.VertexWeights.size() || weight.mWeight <= 0.0f)
                {
                    continue;
                }
                ImportedSkinWeight& dest = skin.VertexWeights[weight.mVertexId];
                for (uint32_t slot = 0; slot < 4; ++slot)
                {
                    if (dest.Weights[slot] <= 0.0f)
                    {
                        dest.JointIndices[slot] = static_cast<uint32_t>(joint);
                        dest.Weights[slot] = weight.mWeight;
                        break;
                    }
                }
            }
        }
        for (ImportedSkinWeight& dest : skin.VertexWeights)
        {
            float total = 0.0f;
            for (float w : dest.Weights) total += w;
            if (total > 1e-6f)
            {
                for (float& w : dest.Weights) w /= total;
            }
            else
            {
                dest.Weights[0] = 1.0f;
            }
        }
        result.Skeletons.push_back(std::move(skeleton));
        result.MeshSkins.push_back(std::move(skin));
    }

    for (uint32_t a = 0; a < scene->mNumAnimations; ++a)
    {
        const aiAnimation* animation = scene->mAnimations[a];
        if (!animation) continue;
        const float ticksPerSecond = animation->mTicksPerSecond > 0.0
            ? static_cast<float>(animation->mTicksPerSecond) : 25.0f;
        ImportedAnimationClip clip;
        clip.Name = animation->mName.C_Str();
        clip.TicksPerSecond = ticksPerSecond;
        clip.Duration = static_cast<float>(animation->mDuration) / ticksPerSecond;
        clip.Tracks.reserve(animation->mNumChannels);
        for (uint32_t c = 0; c < animation->mNumChannels; ++c)
        {
            const aiNodeAnim* channel = animation->mChannels[c];
            if (!channel) continue;
            ImportedAnimationTrack track;
            track.NodeName = channel->mNodeName.C_Str();
            for (uint32_t k = 0; k < channel->mNumPositionKeys; ++k)
            {
                const aiVectorKey& key = channel->mPositionKeys[k];
                track.Translations.push_back({
                    static_cast<float>(key.mTime) / ticksPerSecond, FromAi(key.mValue)
                });
            }
            for (uint32_t k = 0; k < channel->mNumRotationKeys; ++k)
            {
                const aiQuatKey& key = channel->mRotationKeys[k];
                track.Rotations.push_back({
                    static_cast<float>(key.mTime) / ticksPerSecond,
                    FromAiQuaternion(key.mValue)
                });
            }
            for (uint32_t k = 0; k < channel->mNumScalingKeys; ++k)
            {
                const aiVectorKey& key = channel->mScalingKeys[k];
                track.Scales.push_back({
                    static_cast<float>(key.mTime) / ticksPerSecond, FromAi(key.mValue)
                });
            }
            clip.Tracks.push_back(std::move(track));
        }
        result.Animations.push_back(std::move(clip));
    }
}

std::shared_ptr<ImportedSceneData> ConvertScene(const aiScene* scene)
{
    if (!scene || !scene->mRootNode)
    {
        return nullptr;
    }
    auto result = std::make_shared<ImportedSceneData>();
    result->Name = scene->mRootNode->mName.C_Str();
    if (result->Name.empty())
    {
        result->Name = "ImportedScene";
    }
    ConvertEmbeddedTextures(scene, *result);

    result->Materials.resize(scene->mNumMaterials);
    for (uint32_t i = 0; i < scene->mNumMaterials; ++i)
    {
        ConvertMaterial(scene->mMaterials[i], result->Materials[i], result->Name);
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

    std::unordered_map<std::string, const aiNode*> nodeByName;
    std::vector<const aiNode*> nodes = { scene->mRootNode };
    while (!nodes.empty())
    {
        const aiNode* node = nodes.back();
        nodes.pop_back();
        nodeByName.emplace(node->mName.C_Str(), node);
        for (uint32_t c = 0; c < node->mNumChildren; ++c)
        {
            nodes.push_back(node->mChildren[c]);
        }
    }
    ConvertSkinsAndAnimations(scene, *result, nodeByName);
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
    // Assimp builds a synthetic filename "$$$___magic___$$$." + pHint when
    // selecting a reader, so the hint must be a bare extension without a dot.
    std::string hint = ToUpperAscii(std::string(hintExtension));
    while (!hint.empty() && hint.front() == '.')
    {
        hint.erase(hint.begin());
    }
    if (hint.empty())
    {
        // Binary glTF starts with the "glTF" magic; otherwise assume JSON glTF.
        hint = (data.size() >= 4 && data[0] == 'g' && data[1] == 'l' &&
                data[2] == 'T' && data[3] == 'F') ? "GLB" : "GLTF";
    }
    Assimp::Importer importer;
    const aiScene* scene = importer.ReadFileFromMemory(
        data.data(), data.size(), kImportFlags, hint.c_str());
    if (!scene)
    {
        AETHER_LOG_ERROR("Resource", "Assimp failed to import memory buffer (hint=",
            hint, "): ", importer.GetErrorString());
        return nullptr;
    }
    return ConvertScene(scene);
}

} // namespace Aether::Resource
