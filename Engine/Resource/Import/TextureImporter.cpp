#include "Resource/Import/TextureImporter.h"

#include <DirectXTex.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <objbase.h>

#include "Core/Logging/Log.h"

namespace Aether::Resource
{

namespace
{

// WIC-based image decoding requires COM to be initialized on the calling thread.
// Keep one initialization per thread for the thread's lifetime: repeatedly calling
// CoInitializeEx/CoUninitialize around imports invalidates WIC's cached COM state.
class ComInitializer
{
public:
    ComInitializer() noexcept
        : m_initialized(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {}
    ~ComInitializer()
    {
        if (m_initialized) CoUninitialize();
    }
    ComInitializer(const ComInitializer&) = delete;
    ComInitializer& operator=(const ComInitializer&) = delete;

private:
    bool m_initialized = false;
};

void EnsureComInitialized() noexcept
{
    static thread_local ComInitializer com;
    (void)com;
}

std::string LowerExtension(std::string_view path)
{
    const std::size_t dot = path.rfind('.');
    if (dot == std::string_view::npos) return {};
    std::string ext(path.substr(dot));
    std::transform(ext.begin(), ext.end(), ext.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

HRESULT LoadImage(std::string_view path, DirectX::ScratchImage& image)
{
    const std::string nativePath(path);
    const std::wstring widePath(nativePath.begin(), nativePath.end());
    const std::string ext = LowerExtension(path);
    if (ext == ".dds")
    {
        return DirectX::LoadFromDDSFile(widePath.c_str(), DirectX::DDS_FLAGS_NONE, nullptr, image);
    }
    if (ext == ".tga")
    {
        return DirectX::LoadFromTGAFile(widePath.c_str(), nullptr, image);
    }
    return DirectX::LoadFromWICFile(widePath.c_str(), DirectX::WIC_FLAGS_NONE, nullptr, image);
}

// Decoded bytes stay in the source's transfer function: DirectXTex WIC/DDS
// decoding + Convert to R8G8B8A8_UNORM performs no sRGB<->linear conversion.
// The GPU upload path (Texture2D) chooses R8G8B8A8_UNORM_SRGB only for
// BaseColor/Emissive maps and keeps Normal/Metallic/Roughness/AO linear.
std::shared_ptr<ImportedTextureData> ConvertToRGBA8(const DirectX::ScratchImage& source)
{
    const DirectX::TexMetadata& metadata = source.GetMetadata();
    if (metadata.width == 0 || metadata.height == 0 || metadata.arraySize == 0)
    {
        return nullptr;
    }

    DirectX::ScratchImage converted;
    const HRESULT hr = DirectX::Convert(
        source.GetImages(), source.GetImageCount(), metadata,
        DXGI_FORMAT_R8G8B8A8_UNORM, DirectX::TEX_FILTER_DEFAULT,
        DirectX::TEX_THRESHOLD_DEFAULT, converted);
    if (FAILED(hr))
    {
        AETHER_LOG_ERROR("Resource", "DirectXTex Convert failed (hr=0x",
            static_cast<uint32_t>(hr), ")");
        return nullptr;
    }

    const DirectX::Image& first = *converted.GetImage(0, 0, 0);
    auto result = std::make_shared<ImportedTextureData>();
    result->Width = static_cast<uint32_t>(first.width);
    result->Height = static_cast<uint32_t>(first.height);
    result->SourceFormat = "RGBA8_UNORM";
    result->RGBA.resize(static_cast<std::size_t>(first.width) * first.height * 4);
    std::memcpy(result->RGBA.data(), first.pixels, result->RGBA.size());
    return result;
}

} // namespace

std::shared_ptr<ImportedTextureData> TextureImporter::ImportFile(std::string_view filePath)
{
    EnsureComInitialized();
    DirectX::ScratchImage image;
    const HRESULT hr = LoadImage(filePath, image);
    if (FAILED(hr))
    {
        AETHER_LOG_ERROR("Resource", "DirectXTex failed to load '",
            std::string(filePath), "' (hr=0x", static_cast<uint32_t>(hr), ")");
        return nullptr;
    }
    return ConvertToRGBA8(image);
}

std::shared_ptr<ImportedTextureData> TextureImporter::ImportFromMemory(
    const uint8_t* data, std::size_t size, std::string_view extension)
{
    if (!data || size == 0)
    {
        return nullptr;
    }
    EnsureComInitialized();
    DirectX::ScratchImage image;
    HRESULT hr = E_FAIL;
    const std::string ext = LowerExtension(extension);
    if (ext == ".dds" ||
        (ext.empty() && size >= 4 && data[0] == 'D' && data[1] == 'D' &&
         data[2] == 'S' && data[3] == ' '))
    {
        hr = DirectX::LoadFromDDSMemory(data, size, DirectX::DDS_FLAGS_NONE, nullptr, image);
    }
    else if (ext == ".tga")
    {
        hr = DirectX::LoadFromTGAMemory(data, size, nullptr, image);
    }
    else
    {
        // WIC handles PNG and JPEG (plus BMP/TIFF) with no gamma conversion.
        hr = DirectX::LoadFromWICMemory(data, size, DirectX::WIC_FLAGS_NONE, nullptr, image);
    }
    if (FAILED(hr))
    {
        AETHER_LOG_ERROR("Resource", "DirectXTex failed to decode memory image (hr=0x",
            static_cast<uint32_t>(hr), ")");
        return nullptr;
    }
    return ConvertToRGBA8(image);
}

} // namespace Aether::Resource
