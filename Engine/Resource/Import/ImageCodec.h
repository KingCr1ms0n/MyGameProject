#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Aether::Resource
{

struct Rgba8Image
{
    uint32_t Width = 0;
    uint32_t Height = 0;
    std::vector<uint8_t> Pixels; // tightly packed RGBA8, top-down

    bool Valid() const
    {
        return Width > 0 && Height > 0 &&
               Pixels.size() == static_cast<std::size_t>(Width) * Height * 4;
    }
};

// Encodes tightly packed RGBA8 pixels to a PNG file (WIC PNG encoder via
// DirectXTex). Returns false on invalid dimensions or encoder failure.
bool SavePngRGBA8(
    const std::filesystem::path& path,
    uint32_t width, uint32_t height, const uint8_t* rgba);

// Decodes a PNG file to tightly packed RGBA8 pixels (DirectXTex WIC decoder).
Rgba8Image LoadPngRGBA8(const std::filesystem::path& path);

} // namespace Aether::Resource
