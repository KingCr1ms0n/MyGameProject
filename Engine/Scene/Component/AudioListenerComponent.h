#pragma once

#include "Scene/EntityId.h"

namespace Aether::Scene
{

// Marks the active 3D audio listener (usually attached to the camera entity).
struct AudioListenerComponent
{
    bool Active = true;
};

} // namespace Aether::Scene
