#pragma once

#include <memory>
#include <string>
#include <string_view>

#include "Resource/Asset/AssetTypes.h"

namespace Aether::Resource
{

// Image decoder using the pinned DirectXTex library. Supports PNG, JPEG,
// BMP, TIFF (WIC), DDS and TGA, returning tightly packed RGBA8 CPU pixels.
class TextureImporter
{
public:
    static std::shared_ptr<ImportedTextureData> ImportFile(std::string_view filePath);
    static std::shared_ptr<ImportedTextureData> ImportFromMemory(
        const uint8_t* data, std::size_t size, std::string_view extension = ".png");
};

} // namespace Aether::Resource
