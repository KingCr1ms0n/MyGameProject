#include "Resource/Asset/AssetId.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <vector>

namespace Aether::Resource
{

const char* AssetTypeToString(AssetType type) noexcept
{
    switch (type)
    {
    case AssetType::Scene: return "Scene";
    case AssetType::Mesh: return "Mesh";
    case AssetType::Texture: return "Texture";
    case AssetType::Material: return "Material";
    case AssetType::Shader: return "Shader";
    case AssetType::Audio: return "Audio";
    case AssetType::Animation: return "Animation";
    default: return "Unknown";
    }
}

AssetType AssetTypeFromString(std::string_view text) noexcept
{
    if (text == "Scene") return AssetType::Scene;
    if (text == "Mesh") return AssetType::Mesh;
    if (text == "Texture") return AssetType::Texture;
    if (text == "Material") return AssetType::Material;
    if (text == "Shader") return AssetType::Shader;
    if (text == "Audio") return AssetType::Audio;
    if (text == "Animation") return AssetType::Animation;
    return AssetType::Unknown;
}

std::string CanonicalizeAssetPath(std::string_view path)
{
    // Convert to forward slashes, lowercase ASCII and collapse "." / " segments.
    std::string normalized;
    normalized.reserve(path.size());
    for (char ch : path)
    {
        if (ch == '\\')
        {
            normalized.push_back('/');
        }
        else
        {
            normalized.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
        }
    }

    // Preserve URI-style scheme separators (e.g. "builtin://cube") intact.
    std::string prefix;
    const std::size_t scheme = normalized.find("://");
    if (scheme != std::string::npos)
    {
        prefix = normalized.substr(0, scheme + 3);
        normalized.erase(0, prefix.size());
    }

    std::vector<std::string_view> segments;
    std::size_t start = 0;
    while (start <= normalized.size())
    {
        const std::size_t slash = normalized.find('/', start);
        const std::size_t end = slash == std::string::npos ? normalized.size() : slash;
        const std::string_view segment(normalized.data() + start, end - start);
        if (!segment.empty() && segment != ".")
        {
            if (segment == ".." && !segments.empty() && segments.back() != "..")
            {
                segments.pop_back();
            }
            else
            {
                segments.push_back(segment);
            }
        }
        if (slash == std::string::npos)
        {
            break;
        }
        start = slash + 1;
    }

    std::string result = prefix;
    for (std::size_t i = 0; i < segments.size(); ++i)
    {
        if (i > 0) result.push_back('/');
        result.append(segments[i]);
    }
    return result;
}

namespace
{

constexpr uint64_t kFnvOffsetBasis = 14695981039346656037ull;
constexpr uint64_t kFnvPrime = 1099511628211ull;

uint64_t Fnv1a64(std::string_view text, uint64_t seed) noexcept
{
    uint64_t hash = seed;
    for (unsigned char byte : text)
    {
        hash ^= static_cast<uint64_t>(byte);
        hash *= kFnvPrime;
    }
    return hash;
}

} // namespace

AssetId AssetId::FromPath(AssetType type, std::string_view relativePath)
{
    if (type == AssetType::Unknown)
    {
        return Invalid();
    }
    const std::string canonical = CanonicalizeAssetPath(relativePath);
    if (canonical.empty())
    {
        return Invalid();
    }
    const uint64_t seed = Fnv1a64(std::string_view(AssetTypeToString(type)), kFnvOffsetBasis);
    const uint64_t hash = Fnv1a64(canonical, seed ^ kFnvPrime);
    return AssetId(hash == 0 ? 1 : hash, type);
}

std::string AssetId::ToString() const
{
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%s:%016llx",
        AssetTypeToString(m_type), static_cast<unsigned long long>(m_hash));
    return buffer;
}

} // namespace Aether::Resource
