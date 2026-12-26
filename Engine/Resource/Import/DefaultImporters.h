#pragma once

#include "Resource/Asset/AssetManager.h"

namespace Aether::Resource
{

// Wires the pinned Assimp (glTF) and DirectXTex (image) importers into an
// AssetManager using the manager's root directory for relative path resolution.
void RegisterDefaultImporters(AssetManager& assets);

} // namespace Aether::Resource
