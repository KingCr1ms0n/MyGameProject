#include "Gameplay/Interaction/InteractionSystem.h"

#include "Core/Math/MathUtils.h"
#include "Core/Math/Vector3.h"
#include "Gameplay/Inventory/InventorySystem.h"
#include "Physics/PhysicsWorld.h"
#include "Renderer/Scene/Camera.h"
#include "Scene/Component/CharacterStatsComponent.h"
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
           interaction.MaxDistance > 0.0f &&
           interaction.CooldownSeconds <= 0.0f;
}

void SetFeedback(std::string* feedback, std::string message)
{
    if (feedback)
    {
        *feedback = std::move(message);
    }
}

std::string ItemLabel(const InventorySystem& inventory, const std::string& itemId)
{
    if (const auto* def = inventory.FindDef(itemId))
    {
        return def->Name;
    }
    return itemId;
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

void InteractionSystem::Tick(Scene::World& world, float deltaTime) noexcept
{
    if (deltaTime <= 0.0f)
    {
        return;
    }
    world.ForEachComponent<Scene::InteractionComponent>(
        [deltaTime](Scene::EntityId, Scene::InteractionComponent& interaction)
    {
        if (interaction.CooldownSeconds > 0.0f)
        {
            interaction.CooldownSeconds = Math::Clamp(
                interaction.CooldownSeconds - deltaTime, 0.0f, interaction.CooldownSeconds);
        }
    });
}

const InteractionCandidate* InteractionSystem::GetCurrentCandidate() const noexcept
{
    return m_hasCandidate ? &m_candidate : nullptr;
}

bool InteractionSystem::Execute(Scene::World& world, Scene::EntityId player,
                                InventorySystem& inventory, Physics::PhysicsWorld& /*physics*/,
                                std::string* feedback)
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
            SetFeedback(feedback, "\u80cc\u5305\u5df2\u6ee1\u6216\u8d85\u91cd\uff0c\u65e0\u6cd5\u62fe\u53d6");
            return false;
        }
        SetFeedback(feedback, "\u5df2\u62fe\u53d6 " + ItemLabel(inventory, interaction->Payload));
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
        SetFeedback(feedback, doorInteraction->DoorOpen
            ? "\u5df2\u6253\u5f00\u5e84\u56ed\u6b63\u95e8"
            : "\u5df2\u5173\u95ed\u5e84\u56ed\u6b63\u95e8");
        return true;
    }
    case Scene::InteractionKind::InspectDiningTable:
        if (interaction->Prompt.rfind("E: ", 0) == 0)
        {
            SetFeedback(feedback, interaction->Prompt.substr(3));
        }
        else
        {
            SetFeedback(feedback, interaction->Prompt);
        }
        return true;
    case Scene::InteractionKind::Harvest:
    {
        if (interaction->Payload.empty() ||
            !inventory.AddItem(world, player, interaction->Payload, 1))
        {
            SetFeedback(feedback, "\u80cc\u5305\u5df2\u6ee1\u6216\u8d85\u91cd\uff0c\u65e0\u6cd5\u91c7\u96c6");
            return false;
        }
        interaction->CooldownSeconds = interaction->CooldownDuration > 0.0f
            ? interaction->CooldownDuration : 10.0f;
        SetFeedback(feedback, "\u5df2\u91c7\u96c6 " + ItemLabel(inventory, interaction->Payload) +
            "\uff08\u79cd\u7c7b\u4f1a\u968f\u65f6\u95f4\u6062\u590d\uff09");
        ClearCandidate();
        return true;
    }
    case Scene::InteractionKind::DrinkWater:
    {
        auto* stats = world.GetComponent<Scene::CharacterStatsComponent>(player);
        if (!stats || stats->Thirst >= stats->MaxThirst)
        {
            SetFeedback(feedback, "\u53e3\u6e34\u5ea6\u5df2\u6ee1");
            return false;
        }
        const float restore = Math::Clamp(stats->MaxThirst - stats->Thirst, 0.0f, 35.0f);
        stats->Thirst = Math::Clamp(stats->Thirst + restore, 0.0f, stats->MaxThirst);
        SetFeedback(feedback, "\u996e\u7528\u6eaa\u6c34\uff0c\u53e3\u6e34\u5ea6 +" +
            std::to_string(static_cast<int>(restore)));
        return true;
    }
    default:
        return false;
    }
}

} // namespace Aether::Gameplay
