#pragma once

#include <cstddef>
#include <memory>
#include <vector>

#include "Core/Math/Vector3.h"
#include "Physics/PhysicsTypes.h"
#include "Scene/EntityId.h"
#include "Scene/World.h"

namespace Aether::Physics
{

struct RayCastHit
{
    Scene::EntityId Entity = Scene::EntityId::Invalid();
    Math::Vector3 Position{};
    Math::Vector3 Normal{};
    float Distance = 0.0f;
};

// Jolt Physics integration. Owns the simulation world, maps Scene::World
// PhysicsComponent entities to Jolt bodies, steps the simulation, writes
// transforms back to the ECS and exposes contact / activation events.
// PIMPL keeps Jolt headers out of the engine's public interfaces.
class PhysicsWorld
{
public:
    PhysicsWorld();
    ~PhysicsWorld();
    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    bool Initialize();
    void Shutdown();
    bool IsInitialized() const noexcept;

    void SetGravity(const Math::Vector3& gravity);
    const Math::Vector3& GetGravity() const noexcept;

    // Registers triangle mesh geometry for entities using
    // PhysicsComponent::ShapeType::Mesh (engine left-handed coordinates).
    void RegisterStaticMesh(
        Scene::EntityId id,
        const std::vector<Math::Vector3>& vertices,
        const std::vector<uint32_t>& indices);

    // Creates, updates and removes Jolt bodies to match PhysicsComponent state.
    bool SyncWorld(Scene::World& world);

    // Advances the simulation by deltaTime and writes dynamic body transforms
    // back to the corresponding TransformComponent instances.
    void Step(float deltaTime, Scene::World& world);

    // Drains queued contact / activation events since the last call.
    std::vector<PhysicsEvent> PollEvents();

    // World-space ray cast returning the closest hit entity.
    bool RayCast(
        const Math::Vector3& origin, const Math::Vector3& direction,
        float maxDistance, RayCastHit& out) const;

    bool ApplyImpulse(Scene::EntityId id, const Math::Vector3& impulse);
    std::size_t GetBodyCount() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace Aether::Physics
