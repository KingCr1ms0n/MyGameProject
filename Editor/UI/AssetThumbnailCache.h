#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace Aether::Editor
{

enum class AssetKind : uint8_t
{
    Image = 0,
    Model,
    Scene,
    Prefab,
    Material,
    Audio,
    Other
};

AssetKind ClassifyAsset(const std::filesystem::path& path);
const char* AssetKindName(AssetKind kind) noexcept;

struct AssetThumbnail
{
    uint32_t Width = 0;
    uint32_t Height = 0;
    std::vector<uint8_t> Pixels; // tightly packed RGBA8

    bool Valid() const noexcept
    {
        return Width > 0 && Height > 0 &&
               Pixels.size() == static_cast<std::size_t>(Width) * Height * 4;
    }
};

struct AssetThumbnailStats
{
    std::size_t HitCount = 0;
    std::size_t MissCount = 0;
    std::size_t DecodeFailureCount = 0;
    std::size_t EntryCount = 0;
};

// CPU-side thumbnail generator. Uses ImageCodec for PNG assets and generates
// deterministic kind-colored placeholders for other asset types. The EditorUI
// uploads the resulting RGBA8 buffer to a GPU texture on demand.
class AssetThumbnailCache
{
public:
    explicit AssetThumbnailCache(uint32_t size = 64) noexcept;

    const AssetThumbnail* GetOrGenerate(const std::filesystem::path& path);
    bool Invalidate(const std::filesystem::path& path);
    void Clear() noexcept;
    AssetThumbnailStats GetStats() const;

    static AssetThumbnail GeneratePlaceholder(AssetKind kind, uint32_t size);
    static AssetThumbnail Downsample(const uint8_t* rgba,
        uint32_t srcWidth, uint32_t srcHeight, uint32_t size);

private:
    uint32_t m_size;
    mutable std::mutex m_mutex;
    std::unordered_map<std::string, AssetThumbnail> m_thumbnails;
    AssetThumbnailStats m_stats;
};

} // namespace Aether::Editor
