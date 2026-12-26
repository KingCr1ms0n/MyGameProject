#include "Resource/Material/MaterialResource.h"

#include <cctype>

namespace Aether::Resource
{

namespace
{

bool IsAbsolutePath(std::string_view path)
{
    if (path.size() >= 2 && std::isalpha(static_cast<unsigned char>(path[0])) && path[1] == ':')
    {
        return true;
    }
    return !path.empty() && (path[0] == '/' || path[0] == '\\');
}

std::string CombineRelative(std::string_view baseDirectory, std::string_view path)
{
    if (path.empty() || IsAbsolutePath(path))
    {
        return std::string(path);
    }
    if (baseDirectory.empty())
    {
        return std::string(path);
    }
    std::string joined(baseDirectory);
    if (joined.back() != '/' && joined.back() != '\\')
    {
        joined.push_back('/');
    }
    joined.append(path);
    return joined;
}

} // namespace

MaterialResource MaterialResource::FromImported(
    const ImportedMaterialData& source, std::string_view baseDirectory)
{
    MaterialResource material;
    material.Name = source.Name;
    material.BaseColor = source.BaseColorFactor;
    material.Metallic = source.MetallicFactor;
    material.Roughness = source.RoughnessFactor;
    material.Emissive = source.EmissiveFactor;
    material.DoubleSided = source.DoubleSided;

    material.BaseColorTexture = AssetId::FromPath(AssetType::Texture,
        CombineRelative(baseDirectory, source.BaseColorTexturePath));
    material.NormalTexture = AssetId::FromPath(AssetType::Texture,
        CombineRelative(baseDirectory, source.NormalTexturePath));
    material.MetallicRoughnessTexture = AssetId::FromPath(AssetType::Texture,
        CombineRelative(baseDirectory, source.MetallicRoughnessTexturePath));
    return material;
}

} // namespace Aether::Resource
