#include "Resource/Import/ImageCodec.h"

#include <DirectXTex.h>
#include <objbase.h>
#include <wincodec.h>

#include <cstring>

#include "Core/Logging/Log.h"
#include "Resource/Import/TextureImporter.h"

namespace Aether::Resource
{

namespace
{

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

std::wstring ToWide(const std::filesystem::path& path)
{
    return path.wstring();
}

} // namespace

bool SavePngRGBA8(
    const std::filesystem::path& path,
    uint32_t width, uint32_t height, const uint8_t* rgba)
{
    if (width == 0 || height == 0 || !rgba)
    {
        return false;
    }
    EnsureComInitialized();

    DirectX::ScratchImage image;
    const HRESULT initHr = image.Initialize2D(
        DXGI_FORMAT_R8G8B8A8_UNORM, width, height, 1, 1);
    if (FAILED(initHr))
    {
        AETHER_LOG_ERROR("Resource", "ScratchImage::Initialize2D failed (hr=0x",
            static_cast<uint32_t>(initHr), ")");
        return false;
    }

    const std::size_t bytes = static_cast<std::size_t>(width) * height * 4;
    std::memcpy(image.GetPixels(), rgba, bytes);

    std::error_code ec;
    const auto parent = path.parent_path();
    if (!parent.empty())
    {
        std::filesystem::create_directories(parent, ec);
    }

    const std::wstring widePath = ToWide(path);
    const HRESULT hr = DirectX::SaveToWICFile(
        *image.GetImage(0, 0, 0), DirectX::WIC_FLAGS_NONE,
        GUID_ContainerFormatPng, widePath.c_str());
    if (FAILED(hr))
    {
        AETHER_LOG_ERROR("Resource", "DirectXTex SaveToWICFile PNG failed for '",
            path.string(), "' (hr=0x", static_cast<uint32_t>(hr), ")");
        return false;
    }
    return true;
}

Rgba8Image LoadPngRGBA8(const std::filesystem::path& path)
{
    Rgba8Image result;
    TextureImporter importer;
    auto decoded = importer.ImportFile(path.string());
    if (!decoded || decoded->Width == 0 || decoded->Height == 0)
    {
        return result;
    }
    result.Width = decoded->Width;
    result.Height = decoded->Height;
    result.Pixels = std::move(decoded->RGBA);
    return result;
}

} // namespace Aether::Resource
