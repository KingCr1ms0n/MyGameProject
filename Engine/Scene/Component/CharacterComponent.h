#pragma once

#include <cstdint>

namespace Aether::Scene
{

// OW-016: data-driven character controller description attached to ECS
// entities. Runtime state is written back by Gameplay::CharacterController
// and round-trips through SceneSerializer ("character" node).
struct CharacterComponent
{
    enum class ControlMode : uint8_t { FreeFly = 0, Character = 1 };
    enum class MovementState : uint8_t
    {
        Idle = 0,
        Walk = 1,
        Run = 2,
        Jump = 3,
        Fall = 4,
        Swim = 5
    };

    float Radius = 0.35f;
    float HalfHeight = 0.85f;
    float MaxSlopeDegrees = 48.0f;
    float MaxStepHeight = 0.45f;
    float WalkSpeed = 3.5f;
    float RunSpeed = 7.0f;
    float JumpSpeed = 5.5f;
    float SwimSpeed = 2.2f;
    float Gravity = -18.0f;
    float EyeHeight = 1.55f;
    float CameraDistance = 4.2f;
    float CameraHeight = 1.8f;
    float CameraCollisionPadding = 0.25f;
    float WaterLevel = -10000.0f; // below any reachable terrain == no water surface
    ControlMode Mode = ControlMode::FreeFly;
    MovementState State = MovementState::Idle;
    bool Enabled = true;
};

} // namespace Aether::Scene
