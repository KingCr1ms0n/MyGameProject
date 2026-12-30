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
    Harvest,
    DrinkWater,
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
    // M8-03: repeatable harvest points (item id in Payload). CooldownSeconds is
    // the remaining time and CooldownDuration is applied after each harvest.
    float           CooldownSeconds = 0.0f;
    float           CooldownDuration = 0.0f;
};

} // namespace Aether::Scene
