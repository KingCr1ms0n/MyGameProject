#include "Resource/Asset/AssetTypes.h"

namespace Aether::Resource
{

const char* AssetOriginToString(AssetOrigin origin) noexcept
{
    switch (origin)
    {
    case AssetOrigin::Source: return "Source";
    case AssetOrigin::Imported: return "Imported";
    case AssetOrigin::Runtime: return "Runtime";
    case AssetOrigin::GPU: return "GPU";
    default: return "Unknown";
    }
}

} // namespace Aether::Resource
