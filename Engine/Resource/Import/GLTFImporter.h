#pragma once

#include <memory>
#include <string>
#include <string_view>

#include "Resource/Asset/AssetTypes.h"

namespace Aether::Resource
{

// glTF 2.0 (and other Assimp-supported formats) importer restricted to the
// glTF loader in the pinned Assimp build. Converts to the engine's left-handed
// row-vector coordinate convention and produces CPU-only runtime data.
class GLTFImporter
{
public:
    static std::shared_ptr<ImportedSceneData> ImportFile(std::string_view filePath);
    static std::shared_ptr<ImportedSceneData> ImportFromMemory(
        std::string_view data, std::string_view hintExtension = ".gltf");
};

} // namespace Aether::Resource
