#pragma once

#include <string>

#include "Core/Math/Vector3.h"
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
    bool DoubleSided = false;

    AssetId BaseColorTexture;
    AssetId NormalTexture;
    AssetId MetallicRoughnessTexture;

    static MaterialResource Default() { return MaterialResource{}; }
    static MaterialResource FromImported(
        const ImportedMaterialData& source, std::string_view baseDirectory);
};

} // namespace Aether::Resource
