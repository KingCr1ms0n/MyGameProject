#include "Editor/UI/AssetThumbnailCache.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <utility>

#include "Resource/Import/ImageCodec.h"

namespace Aether::Editor
{

namespace
{

std::string LowerExtension(const std::filesystem::path& path)
{
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return ext;
}

std::array<uint8_t, 3> KindColor(AssetKind kind) noexcept
{
    switch (kind)
    {
    case AssetKind::Image:    return { 80, 170, 235 };
    case AssetKind::Model:    return { 225, 150, 80 };
    case AssetKind::Scene:    return { 120, 205, 130 };
    case AssetKind::Prefab:   return { 200, 130, 225 };
    case AssetKind::Material: return { 225, 195, 90 };
    case AssetKind::Audio:    return { 100, 190, 200 };
    default:                  return { 145, 145, 160 };
    }
}

} // namespace

AssetKind ClassifyAsset(const std::filesystem::path& path)
{
    const std::string ext = LowerExtension(path);
    if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" ||
        ext == ".dds" || ext == ".tga" || ext == ".bmp")
    {
        return AssetKind::Image;
    }
    if (ext == ".gltf" || ext == ".glb" || ext == ".obj" || ext == ".fbx")
    {
        return AssetKind::Model;
    }
    if (ext == ".json" && path.generic_string().find(".scene.json") != std::string::npos)
    {
        return AssetKind::Scene;
    }
    if (ext == ".json" && path.generic_string().find(".prefab.json") != std::string::npos)
    {
        return AssetKind::Prefab;
    }
    if (ext == ".mat" || ext == ".material")
    {
        return AssetKind::Material;
    }
    if (ext == ".wav" || ext == ".mp3" || ext == ".ogg")
    {
        return AssetKind::Audio;
    }
    return AssetKind::Other;
}

const char* AssetKindName(AssetKind kind) noexcept
{
    switch (kind)
    {
    case AssetKind::Image:    return "Image";
    case AssetKind::Model:    return "Model";
    case AssetKind::Scene:    return "Scene";
    case AssetKind::Prefab:   return "Prefab";
    case AssetKind::Material: return "Material";
    case AssetKind::Audio:    return "Audio";
    default:                  return "Other";
    }
}

AssetThumbnailCache::AssetThumbnailCache(uint32_t size) noexcept
    : m_size(std::max<uint32_t>(8, size))
{
}

AssetThumbnail AssetThumbnailCache::GeneratePlaceholder(AssetKind kind, uint32_t size)
{
    AssetThumbnail thumb;
    thumb.Width = size;
    thumb.Height = size;
    thumb.Pixels.resize(static_cast<std::size_t>(size) * size * 4);
    const auto color = KindColor(kind);
    for (uint32_t y = 0; y < size; ++y)
    {
        for (uint32_t x = 0; x < size; ++x)
        {
            const bool checker = ((x / 8) + (y / 8)) % 2 == 0;
            const float shade = checker ? 0.85f : 0.62f;
            const std::size_t offset = (static_cast<std::size_t>(y) * size + x) * 4;
            thumb.Pixels[offset + 0] = static_cast<uint8_t>(color[0] * shade);
            thumb.Pixels[offset + 1] = static_cast<uint8_t>(color[1] * shade);
            thumb.Pixels[offset + 2] = static_cast<uint8_t>(color[2] * shade);
            thumb.Pixels[offset + 3] = 255;
        }
    }
    return thumb;
}

AssetThumbnail AssetThumbnailCache::Downsample(const uint8_t* rgba,
    uint32_t srcWidth, uint32_t srcHeight, uint32_t size)
{
    AssetThumbnail thumb;
    if (!rgba || srcWidth == 0 || srcHeight == 0 || size == 0)
    {
        return thumb;
    }
    thumb.Width = size;
    thumb.Height = size;
    thumb.Pixels.resize(static_cast<std::size_t>(size) * size * 4);
    for (uint32_t y = 0; y < size; ++y)
    {
        const uint32_t y0 = y * srcHeight / size;
        const uint32_t y1 = std::max(y0 + 1, (y + 1) * srcHeight / size);
        for (uint32_t x = 0; x < size; ++x)
        {
            const uint32_t x0 = x * srcWidth / size;
            const uint32_t x1 = std::max(x0 + 1, (x + 1) * srcWidth / size);
            uint32_t sum[4] = { 0, 0, 0, 0 };
            uint32_t count = 0;
            for (uint32_t sy = y0; sy < y1 && sy < srcHeight; ++sy)
            {
                for (uint32_t sx = x0; sx < x1 && sx < srcWidth; ++sx)
                {
                    const std::size_t offset = (static_cast<std::size_t>(sy) * srcWidth + sx) * 4;
                    for (uint32_t c = 0; c < 4; ++c)
                    {
                        sum[c] += rgba[offset + c];
                    }
                    ++count;
                }
            }
            const std::size_t dst = (static_cast<std::size_t>(y) * size + x) * 4;
            for (uint32_t c = 0; c < 4; ++c)
            {
                thumb.Pixels[dst + c] = static_cast<uint8_t>(count ? sum[c] / count : 0);
            }
        }
    }
    return thumb;
}

const AssetThumbnail* AssetThumbnailCache::GetOrGenerate(
    const std::filesystem::path& path)
{
    const std::string key = path.generic_string();
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_thumbnails.find(key);
    if (it != m_thumbnails.end())
    {
        ++m_stats.HitCount;
        return &it->second;
    }
    ++m_stats.MissCount;

    AssetThumbnail thumb;
    const AssetKind kind = ClassifyAsset(path);
    if (kind == AssetKind::Image && LowerExtension(path) == ".png")
    {
        const auto image = Resource::LoadPngRGBA8(path);
        if (image.Valid())
        {
            thumb = Downsample(image.Pixels.data(), image.Width, image.Height, m_size);
        }
        else
        {
            ++m_stats.DecodeFailureCount;
        }
    }
    if (!thumb.Valid())
    {
        thumb = GeneratePlaceholder(kind, m_size);
    }
    const auto [inserted, _] = m_thumbnails.emplace(key, std::move(thumb));
    (void)_;
    return &inserted->second;
}

bool AssetThumbnailCache::Invalidate(const std::filesystem::path& path)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_thumbnails.erase(path.generic_string()) > 0;
}

void AssetThumbnailCache::Clear() noexcept
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_thumbnails.clear();
}

AssetThumbnailStats AssetThumbnailCache::GetStats() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    AssetThumbnailStats stats = m_stats;
    stats.EntryCount = m_thumbnails.size();
    return stats;
}

} // namespace Aether::Editor
