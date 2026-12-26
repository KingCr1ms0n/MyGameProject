#include "Resource/Import/DefaultImporters.h"

#include "Resource/Asset/AssetTypes.h"
#include "Resource/Import/GLTFImporter.h"
#include "Resource/Import/TextureImporter.h"

namespace Aether::Resource
{

void RegisterDefaultImporters(AssetManager& assets)
{
    assets.RegisterImporter(AssetType::Mesh, [&assets](const std::string& path)
    {
        return std::static_pointer_cast<void>(
            GLTFImporter::ImportFile(assets.ResolveFilePath(path).string()));
    });
    assets.RegisterImporter(AssetType::Scene, [&assets](const std::string& path)
    {
        return std::static_pointer_cast<void>(
            GLTFImporter::ImportFile(assets.ResolveFilePath(path).string()));
    });
    assets.RegisterImporter(AssetType::Texture, [&assets](const std::string& path)
    {
        return std::static_pointer_cast<void>(
            TextureImporter::ImportFile(assets.ResolveFilePath(path).string()));
    });
}

} // namespace Aether::Resource
