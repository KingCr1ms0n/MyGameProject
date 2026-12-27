#pragma once

#include <cstdint>

#include "Scene/EntityId.h"

namespace Aether::Physics
{

enum class PhysicsEventType : uint8_t
{
    ContactAdded = 0,
    ContactPersisted = 1,
    ContactRemoved = 2,
    BodyActivated = 3,
    BodyDeactivated = 4
};

struct PhysicsEvent
{
    PhysicsEventType Type = PhysicsEventType::ContactAdded;
    Scene::EntityId EntityA = Scene::EntityId::Invalid();
    Scene::EntityId EntityB = Scene::EntityId::Invalid();
    uint32_t BodyHandle = 0;
};

} // namespace Aether::Physics
