#pragma once

#include <cstdint>

#include "Resource/Asset/AssetId.h"

namespace Aether::Scene
{

struct MeshRendererComponent
{
    Resource::AssetId MeshAsset;
    Resource::AssetId MaterialAsset;
    bool Visible = true;
    bool CastShadow = true;
    bool ReceiveShadow = true;
    // If >= 0, only this submesh is drawn; negative draws every submesh.
    int32_t SubmeshIndex = -1;
};

} // namespace Aether::Scene
