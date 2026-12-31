#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector2.h"
#include "Core/Math/Vector3.h"
#include "Core/Math/Vector4.h"
#include "Resource/Asset/AssetId.h"

namespace Aether::Resource
{

// Asset lifecycle stages: source file -> imported CPU data -> runtime resource
// -> GPU resource. AssetManager tracks which stage each record has reached.
enum class AssetOrigin : uint8_t
{
    Source = 0,
    Imported = 1,
    Runtime = 2,
    GPU = 3
};

const char* AssetOriginToString(AssetOrigin origin) noexcept;

struct ImportedVertex
{
    Math::Vector3 Position{};
    Math::Vector3 Normal{};
    Math::Vector3 Tangent{};
    Math::Vector2 TexCoord{};
};

struct ImportedSubmesh
{
    uint32_t FirstIndex = 0;
    uint32_t IndexCount = 0;
    uint32_t MaterialIndex = 0;
    std::string Name;
};

struct ImportedMeshData
{
    std::string Name;
    std::vector<ImportedVertex> Vertices;
    std::vector<uint32_t> Indices;
    std::vector<ImportedSubmesh> Submeshes;
};

struct ImportedTextureData
{
    uint32_t Width = 0;
    uint32_t Height = 0;
    std::vector<uint8_t> RGBA; // tightly packed RGBA8, top-to-bottom
    std::string SourceFormat;
    // Embedded glTF textures (GLB / data URI) carry their encoded file bytes
    // (PNG/JPEG) and an "embedded://<scene>/<index>" logical name so the
    // texture importer can decode them without an external file on disk.
    std::string Name;
    std::string Extension;
    std::vector<uint8_t> EncodedBytes;
};

// glTF 2.0 alpha mode (exported by Assimp as AI_MATKEY_GLTF_ALPHAMODE).
enum class MaterialAlphaMode : uint8_t
{
    Opaque = 0,
    Mask = 1,
    Blend = 2
};

struct ImportedMaterialData
{
    std::string Name;
    Math::Vector4 BaseColorFactor = { 0.8f, 0.8f, 0.8f, 1.0f };
    float MetallicFactor = 0.0f;
    float RoughnessFactor = 0.5f;
    Math::Vector3 EmissiveFactor{};
    float EmissiveIntensity = 1.0f;
    float OcclusionStrength = 1.0f;
    float NormalScale = 1.0f;
    bool DoubleSided = false;
    MaterialAlphaMode AlphaMode = MaterialAlphaMode::Opaque;
    float AlphaCutoff = 0.5f;
    // Assimp aiUVTransform components: translation (xy), scaling (xy), rotation (radians).
    Math::Vector4 UVTransform = { 0.0f, 0.0f, 1.0f, 1.0f };
    float UVRotation = 0.0f;
    bool HasUVTransform = false;
    // True when AO is packed into the R channel of MetallicRoughnessTexture
    // (glTF ORM convention: R=AO, G=Roughness, B=Metallic).
    bool CombinedORM = false;
    std::string BaseColorTexturePath;
    std::string NormalTexturePath;
    // glTF metallicRoughnessTexture: G=Roughness, B=Metallic (and optionally R=AO).
    std::string MetallicRoughnessTexturePath;
    // glTF occlusionTexture: R=AO (Assimp maps it to aiTextureType_LIGHTMAP).
    std::string OcclusionTexturePath;
    std::string EmissiveTexturePath;
};

struct ImportedNode
{
    std::string Name;
    int32_t ParentIndex = -1;
    Math::Vector3 Translation{};
    Math::Vector3 Rotation{}; // Euler radians, Z -> Y -> X order
    Math::Vector3 Scale = Math::Vector3::One();
    bool UseCustomLocalMatrix = false;
    Math::Matrix4x4 LocalMatrix = Math::Matrix4x4::Identity();
    int32_t MeshIndex = -1;
    std::vector<uint32_t> MaterialIndices; // per submesh override
};

// Stage 8: skeletal animation and skinning data produced by the glTF importer.
struct ImportedSkinWeight
{
    std::array<uint32_t, 4> JointIndices{ 0, 0, 0, 0 };
    std::array<float, 4> Weights{ 1.0f, 0.0f, 0.0f, 0.0f };
};

struct ImportedSkeletonData
{
    std::string Name;
    std::vector<std::string> BoneNames;
    std::vector<int32_t> BoneParentIndices;
    std::vector<Math::Matrix4x4> InverseBindPoses;
    std::vector<Math::Vector3> RestTranslations;
    std::vector<Math::Vector4> RestRotations = { { 0.0f, 0.0f, 0.0f, 1.0f } };
    std::vector<Math::Vector3> RestScales = { Math::Vector3::One() };
};

struct ImportedMeshSkin
{
    int32_t MeshIndex = -1;
    int32_t SkeletonIndex = -1;
    std::vector<ImportedSkinWeight> VertexWeights;
};

struct ImportedVectorKey
{
    float Time = 0.0f;
    Math::Vector3 Value{};
};

struct ImportedQuaternionKey
{
    float Time = 0.0f;
    Math::Vector4 Value = { 0.0f, 0.0f, 0.0f, 1.0f };
};

struct ImportedAnimationTrack
{
    std::string NodeName;
    std::vector<ImportedVectorKey> Translations;
    std::vector<ImportedQuaternionKey> Rotations;
    std::vector<ImportedVectorKey> Scales;
};

struct ImportedAnimationClip
{
    std::string Name;
    float Duration = 0.0f;
    float TicksPerSecond = 1.0f;
    std::vector<ImportedAnimationTrack> Tracks;
};

struct ImportedSceneData
{
    std::string Name;
    std::vector<ImportedMeshData> Meshes;
    std::vector<ImportedTextureData> Textures;
    std::vector<ImportedMaterialData> Materials;
    std::vector<ImportedNode> Nodes;
    std::vector<ImportedSkeletonData> Skeletons;
    std::vector<ImportedMeshSkin> MeshSkins;
    std::vector<ImportedAnimationClip> Animations;
};

} // namespace Aether::Resource
