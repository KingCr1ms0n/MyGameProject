#pragma once

#include <cstdint>

#include "Core/Math/Vector3.h"
#include "Scene/EntityId.h"

namespace Aether::Scene
{

// Data-driven collision / rigid-body description synced with Jolt Physics.
struct PhysicsComponent
{
    enum class ShapeType : uint8_t { Box = 0, Sphere = 1, Capsule = 2, Mesh = 3 };
    enum class MotionType : uint8_t { Static = 0, Dynamic = 1, Kinematic = 2 };

    ShapeType Shape = ShapeType::Box;
    MotionType Motion = MotionType::Static;
    Math::Vector3 HalfExtents = { 0.5f, 0.5f, 0.5f };
    float Radius = 0.5f;
    float HalfHeight = 0.5f; // capsule cylinder half-height
    float Mass = 1.0f;
    float Friction = 0.5f;
    float Restitution = 0.0f;
    bool IsSensor = false;
    bool Enabled = true;
    uint32_t Layer = 0; // 0=Static, 1=Dynamic, 2=Sensor
};

} // namespace Aether::Scene
