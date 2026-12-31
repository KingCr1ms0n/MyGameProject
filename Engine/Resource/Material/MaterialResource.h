#pragma once

#include <string>

#include "Core/Math/Vector4.h"
#include "Resource/Asset/AssetId.h"
#include "Resource/Asset/AssetTypes.h"

namespace Aether::Resource
{

// Runtime PBR material description independent of any GPU-specific shader.
// Texture references use stable AssetIds rather than absolute file paths.
struct MaterialResource
{
    std::string Name;
    Math::Vector4 BaseColor = { 0.8f, 0.8f, 0.8f, 1.0f };
    float Metallic = 0.0f;
    float Roughness = 0.5f;
    Math::Vector3 Emissive{};
    float EmissiveIntensity = 1.0f;
    float OcclusionStrength = 1.0f;
    float NormalScale = 1.0f;
    bool DoubleSided = false;
    MaterialAlphaMode AlphaMode = MaterialAlphaMode::Opaque;
    float AlphaCutoff = 0.5f;
    Math::Vector4 UVTransform = { 0.0f, 0.0f, 1.0f, 1.0f };
    float UVRotation = 0.0f;
    bool HasUVTransform = false;
    // AO packed into R of MetallicRoughnessTexture (glTF ORM convention).
    bool CombinedORM = false;

    AssetId BaseColorTexture;
    AssetId NormalTexture;
    // glTF metallicRoughnessTexture: G=Roughness, B=Metallic.
    AssetId MetallicRoughnessTexture;
    // glTF occlusionTexture: R=AO (or the same asset as MetallicRoughnessTexture
    // when CombinedORM is true).
    AssetId OcclusionTexture;
    AssetId EmissiveTexture;

    static MaterialResource Default() { return MaterialResource{}; }
    static MaterialResource FromImported(
        const ImportedMaterialData& source, std::string_view baseDirectory);
};

} // namespace Aether::Resource
