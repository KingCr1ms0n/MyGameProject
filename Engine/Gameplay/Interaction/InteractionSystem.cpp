#include "Gameplay/Interaction/InteractionSystem.h"

#include "Core/Math/MathUtils.h"
#include "Core/Math/Vector3.h"
#include "Gameplay/Inventory/InventorySystem.h"
#include "Physics/PhysicsWorld.h"
#include "Renderer/Scene/Camera.h"
#include "Scene/Component/TransformComponent.h"
#include "Scene/World.h"

namespace Aether::Gameplay
{

namespace
{

bool IsSelectable(const Scene::InteractionComponent& interaction) noexcept
{
    return interaction.Kind != Scene::InteractionKind::None &&
           interaction.Enabled && !interaction.Consumed &&
           interaction.MaxDistance > 0.0f;
}

void SetCandidate(InteractionCandidate& candidate, bool& hasCandidate,
                  Scene::EntityId id, const Scene::InteractionComponent& interaction,
                  float distance)
{
    candidate.Entity = id;
    candidate.Kind = interaction.Kind;
    candidate.Prompt = interaction.Prompt;
    candidate.Distance = distance;
    hasCandidate = true;
}

} // namespace

void InteractionSystem::ClearCandidate() noexcept
{
    m_candidate = InteractionCandidate{};
    m_hasCandidate = false;
}

void InteractionSystem::Update(Scene::World& world, const Renderer::Camera& camera,
                               const Physics::PhysicsWorld& physics, float maxRayDistance)
{
    ClearCandidate();

    const Math::Vector3 origin = camera.Position;
    const Math::Vector3 dir = camera.GetForwardVector();
    if (maxRayDistance > 0.0f && dir.LengthSquared() > 1.0e-8f)
    {
        Physics::RayCastHit hit;
        if (physics.RayCast(origin, dir, maxRayDistance, hit) && hit.Entity.IsValid())
        {
            const auto* interaction = world.GetComponent<Scene::InteractionComponent>(hit.Entity);
            if (interaction && IsSelectable(*interaction) &&
                hit.Distance <= interaction->MaxDistance)
            {
                SetCandidate(m_candidate, m_hasCandidate, hit.Entity, *interaction, hit.Distance);
                return;
            }
        }
    }

    float bestDistance = 0.0f;
    Scene::EntityId bestEntity = Scene::EntityId::Invalid();
    const Scene::InteractionComponent* bestInteraction = nullptr;

    world.ForEachComponent<Scene::InteractionComponent>(
        [&](Scene::EntityId id, const Scene::InteractionComponent& interaction)
        {
            if (!IsSelectable(interaction))
            {
                return;
            }
            const auto* transform = world.GetComponent<Scene::TransformComponent>(id);
            if (!transform)
            {
                return;
            }
            const float distance = (transform->Position - origin).Length();
            if (distance > interaction.MaxDistance)
            {
                return;
            }
            if (!bestInteraction || distance < bestDistance)
            {
                bestDistance = distance;
                bestEntity = id;
                bestInteraction = &interaction;
            }
        });

    if (bestInteraction)
    {
        SetCandidate(m_candidate, m_hasCandidate, bestEntity, *bestInteraction, bestDistance);
    }
}

const InteractionCandidate* InteractionSystem::GetCurrentCandidate() const noexcept
{
    return m_hasCandidate ? &m_candidate : nullptr;
}

bool InteractionSystem::Execute(Scene::World& world, Scene::EntityId player,
                                InventorySystem& inventory, Physics::PhysicsWorld& /*physics*/)
{
    if (!m_hasCandidate || !m_candidate.Entity.IsValid() || !world.IsAlive(m_candidate.Entity))
    {
        return false;
    }

    auto* interaction = world.GetComponent<Scene::InteractionComponent>(m_candidate.Entity);
    if (!interaction || !IsSelectable(*interaction))
    {
        return false;
    }

    switch (interaction->Kind)
    {
    case Scene::InteractionKind::PickupItem:
    {
        if (!inventory.AddItem(world, player, interaction->Payload, 1))
        {
            return false;
        }
        interaction->Consumed = true;
        world.GetEntity(m_candidate.Entity).Destroy();
        ClearCandidate();
        return true;
    }
    case Scene::InteractionKind::ToggleDoor:
    {
        Scene::EntityId doorId = m_candidate.Entity;
        if (!interaction->Payload.empty())
        {
            const auto named = world.FindEntityByName(interaction->Payload);
            if (named && named.GetId().IsValid() && world.IsAlive(named.GetId()))
            {
                doorId = named.GetId();
            }
        }
        auto* doorInteraction = world.GetComponent<Scene::InteractionComponent>(doorId);
        if (!doorInteraction)
        {
            doorInteraction = interaction;
        }
        doorInteraction->DoorOpen = !doorInteraction->DoorOpen;
        if (doorInteraction != interaction)
        {
            interaction->DoorOpen = doorInteraction->DoorOpen;
        }
        auto* transform = world.GetComponent<Scene::TransformComponent>(doorId);
        if (transform)
        {
            transform->Rotation.Y = doorInteraction->DoorOpen ? Math::kHalfPi : 0.0f;
            transform->RefreshLocal();
        }
        return true;
    }
    case Scene::InteractionKind::InspectDiningTable:
        return true;
    default:
        return false;
    }
}

} // namespace Aether::Gameplay
