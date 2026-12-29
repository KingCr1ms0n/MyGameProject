#pragma once

namespace Aether::Scene
{

// Demo001 contract: authoritative character stats. Initial values come from
// the scene entity node; UI reads this component and never writes its own copy.
struct CharacterStatsComponent
{
    float Health = 100.0f;
    float MaxHealth = 100.0f;
    float Stamina = 100.0f;
    float MaxStamina = 100.0f;
    float Hunger = 100.0f;   // 100 = full
    float MaxHunger = 100.0f;
    float Thirst = 100.0f;   // 100 = hydrated
    float MaxThirst = 100.0f;
    float MovementSpeed = 3.5f;
    float CarryWeight = 0.0f;
    bool  Enabled = true;
};

} // namespace Aether::Scene
