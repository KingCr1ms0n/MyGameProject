#pragma once

#include <string>

#include "Core/Math/Vector3.h"

namespace Aether::Demo001
{

// Demo001 application configuration (M0 contract section 4).
struct Demo001Config
{
    Math::Vector3 SpawnFeetPosition{ 6.0f, 0.0f, 18.0f };
    float SpawnYaw = 3.14159265f; // Facing the manor house
    float MinCameraDistance = 1.2f;
    float MaxCameraDistance = 8.0f;
    float WheelStep = 0.45f;
    float CameraLookSpeed = 0.003f;
    std::string ScenePath = "Content/Scenes/Demo001Manor.scene.json";
    std::string SaveSlot = "default";
    bool StartInCharacterMode = true;
    bool NoSave = false; // --no-save: skip loading and writing save slots

    // Parses --spawn=x,y,z, --character, --scene=<path>, --save-slot=<name>,
    // --no-save. Unknown or malformed arguments are ignored; defaults remain intact.
    static Demo001Config FromCommandLine(int argc, char** argv);
};

} // namespace Aether::Demo001
