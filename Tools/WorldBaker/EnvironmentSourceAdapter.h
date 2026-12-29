#pragma once

#include <filesystem>
#include <string>

#include "Editor/Tools/EnvironmentEditDocument.h"
#include "Tools/WorldBaker/WorldBaker.h"

namespace Aether::Tools
{

// Bridges the OW-019/OW-025 editable environment document to the
// WorldBaker source description without duplicating authoring logic.
class EnvironmentSourceAdapter
{
public:
    static bool LoadFromFile(const std::filesystem::path& path,
        BakeSourceSet& out, std::string& error);
    static BakeSourceSet FromDocument(Aether::Editor::EnvironmentEditDocument& doc);
};

} // namespace Aether::Tools
