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
    // M8-04: sprint exhaustion latch owned by the authoritative stats component
    // (no parallel copy in the UI or controller). Set when sprinting drains
    // Stamina to zero; cleared only after Stamina recovers to the resume
    // threshold, so holding Shift cannot cause run/walk oscillation.
    bool  SprintExhausted = false;
    bool  Enabled = true;
};

} // namespace Aether::Scene
