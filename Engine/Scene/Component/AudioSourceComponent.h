#pragma once

#include <string>

#include "Core/Math/Vector3.h"
#include "Scene/EntityId.h"

namespace Aether::Scene
{

// Data-driven 3D audio emitter attached to an entity; its world transform
// drives the spatialized miniaudio sound position each frame.
struct AudioSourceComponent
{
    std::string AudioPath; // Content-relative WAV path
    float Volume = 1.0f;
    float MinDistance = 1.0f;
    float MaxDistance = 30.0f;
    float Rolloff = 1.0f;
    bool Loop = true;
    bool AutoPlay = true;
    bool Spatialization = true;
    int32_t AttenuationModel = 1; // 0=None, 1=Inverse, 2=Linear, 3=Exponential
    Math::Vector3 LocalOffset{};
    Math::Vector3 Direction{ 0.0f, 0.0f, 1.0f };
    float InnerConeAngle = 360.0f;
    float OuterConeAngle = 360.0f;
    bool Enabled = true;
};

} // namespace Aether::Scene
