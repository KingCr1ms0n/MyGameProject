#pragma once

#include <functional>

#include "Core/Math/Vector3.h"
#include "Scene/Component/CharacterComponent.h"

namespace Aether::Gameplay
{

using ControlMode = Scene::CharacterComponent::ControlMode;
using MovementState = Scene::CharacterComponent::MovementState;

// Frame input consumed by CharacterController. Directions are in world space
// (Y-up, left-handed); look deltas are radians.
struct CharacterInput
{
    Math::Vector3 MoveDirection{ 0.0f, 0.0f, 0.0f };
    float LookDeltaYaw = 0.0f;
    float LookDeltaPitch = 0.0f;
    float WheelDelta = 0.0f; // Raw Win32 mouse wheel delta for camera zoom
    bool Sprint = false;
    bool JumpPressed = false;
};

// Water surface provider: returns world Y of the water plane at (x, z), or a
// value far below the terrain when there is no water.
using WaterLevelProvider = std::function<float(float, float)>;

struct CharacterSnapshot
{
    Math::Vector3 FeetPosition{ 0.0f, 0.0f, 0.0f };
    Math::Vector3 Velocity{ 0.0f, 0.0f, 0.0f };
    Math::Vector3 GroundNormal{ 0.0f, 1.0f, 0.0f };
    Math::Vector3 CameraPosition{ 0.0f, 0.0f, 0.0f };
    float Yaw = 0.0f;
    float Pitch = 0.0f;
    float SlopeDegrees = 0.0f;
    bool Grounded = false;
    bool Swimming = false;
    ControlMode Mode = ControlMode::FreeFly;
    MovementState State = MovementState::Idle;
};

} // namespace Aether::Gameplay
