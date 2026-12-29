#pragma once

#include <cstdint>
#include <string>

namespace Aether::Scene
{

enum class InteractionKind : uint32_t
{
    None = 0,
    PickupItem,
    ToggleDoor,
    InspectDiningTable,
    Custom
};

struct InteractionComponent
{
    InteractionKind Kind = InteractionKind::None;
    float           MaxDistance = 3.0f;
    std::string     Prompt;
    std::string     Payload;
    bool            Enabled = true;
    bool            Consumed = false;
    bool            DoorOpen = false;
};

} // namespace Aether::Scene
