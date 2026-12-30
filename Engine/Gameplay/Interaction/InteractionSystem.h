#pragma once

#include <string>

#include "Scene/Component/InteractionComponent.h"
#include "Scene/EntityId.h"

namespace Aether::Physics
{
class PhysicsWorld;
}

namespace Aether::Renderer
{
class Camera;
}

namespace Aether::Scene
{
class World;
}

namespace Aether::Gameplay
{

class InventorySystem;

struct InteractionCandidate
{
    Scene::EntityId Entity;
    Scene::InteractionKind Kind = Scene::InteractionKind::None;
    std::string Prompt;
    float Distance = 0.0f;
};

// Candidate selection and E-key dispatch for Demo001 interactions.
// Update() caches the current candidate; UI reads it through GetCurrentCandidate().
class InteractionSystem
{
public:
    void Update(Scene::World& world, const Renderer::Camera& camera,
                const Physics::PhysicsWorld& physics, float maxRayDistance = 5.0f);

    // M8-03: advances harvest cooldowns; call once per unpaused simulation frame.
    void Tick(Scene::World& world, float deltaTime) noexcept;

    const InteractionCandidate* GetCurrentCandidate() const noexcept;

    // feedback receives a short UI-only toast for the completed action when non-null.
    bool Execute(Scene::World& world, Scene::EntityId player,
                 InventorySystem& inventory, Physics::PhysicsWorld& physics,
                 std::string* feedback = nullptr);

private:
    void ClearCandidate() noexcept;

    InteractionCandidate m_candidate{};
    bool m_hasCandidate = false;
};

} // namespace Aether::Gameplay
