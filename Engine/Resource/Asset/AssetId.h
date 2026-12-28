#pragma once

#include <cstdint>
#include <cstddef>
#include <functional>
#include <string>
#include <string_view>

namespace Aether::Resource
{

enum class AssetType : uint8_t
{
    Unknown = 0,
    Scene = 1,
    Mesh = 2,
    Texture = 3,
    Material = 4,
    Shader = 5,
    Audio = 6,
    Animation = 7
};

const char* AssetTypeToString(AssetType type) noexcept;
AssetType AssetTypeFromString(std::string_view text) noexcept;

// Stable 64-bit asset identity derived from asset type + canonical relative path.
// Absolute paths, drive letters and separator styles are normalized away so the
// same asset always resolves to the same ID across machines and scene reloads.
class AssetId
{
public:
    constexpr AssetId() noexcept = default;
    constexpr AssetId(uint64_t hash, AssetType type) noexcept
        : m_hash(hash), m_type(type) {}

    static AssetId FromPath(AssetType type, std::string_view relativePath);
    static AssetId Invalid() noexcept { return AssetId{}; }

    constexpr bool IsValid() const noexcept { return m_hash != 0 && m_type != AssetType::Unknown; }
    constexpr uint64_t GetHash() const noexcept { return m_hash; }
    constexpr AssetType GetType() const noexcept { return m_type; }

    std::string ToString() const;

    friend constexpr bool operator==(AssetId, AssetId) noexcept = default;
    friend constexpr auto operator<=>(AssetId, AssetId) noexcept = default;

private:
    uint64_t m_hash = 0;
    AssetType m_type = AssetType::Unknown;
};

static_assert(sizeof(AssetId) == 16, "AssetId layout changed");

std::string CanonicalizeAssetPath(std::string_view path);

} // namespace Aether::Resource

namespace std
{

template <>
struct hash<Aether::Resource::AssetId>
{
    size_t operator()(Aether::Resource::AssetId id) const noexcept
    {
        return static_cast<size_t>(id.GetHash() ^ (static_cast<uint64_t>(id.GetType()) << 32));
    }
};

} // namespace std
