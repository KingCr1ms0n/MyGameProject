#include "Editor/UI/EditorCommandStack.h"

#include <utility>

#include "Editor/UI/EditorState.h"
#include "Scene/Component/MeshRendererComponent.h"
#include "Scene/Component/TransformComponent.h"

namespace Aether::Editor
{

void EditorCommandStack::Execute(EditorCommandPtr command)
{
    if (!command)
    {
        return;
    }
    command->Execute();
    m_undo.push_back(std::move(command));
    if (m_undo.size() > m_maxDepth)
    {
        m_undo.erase(m_undo.begin());
    }
    m_redo.clear();
}

bool EditorCommandStack::Undo()
{
    if (m_undo.empty())
    {
        return false;
    }
    EditorCommandPtr command = std::move(m_undo.back());
    m_undo.pop_back();
    command->Undo();
    m_redo.push_back(std::move(command));
    return true;
}

bool EditorCommandStack::Redo()
{
    if (m_redo.empty())
    {
        return false;
    }
    EditorCommandPtr command = std::move(m_redo.back());
    m_redo.pop_back();
    command->Execute();
    m_undo.push_back(std::move(command));
    return true;
}

void EditorCommandStack::Clear() noexcept
{
    m_undo.clear();
    m_redo.clear();
}

std::string EditorCommandStack::GetUndoName() const
{
    return m_undo.empty() ? std::string{} : m_undo.back()->GetName();
}

std::string EditorCommandStack::GetRedoName() const
{
    return m_redo.empty() ? std::string{} : m_redo.back()->GetName();
}

CreateEntityCommand::CreateEntityCommand(Scene::World& world, std::string name,
    Resource::AssetId meshAsset, Scene::EntityId* outId, TrackedEntityId idSlot)
    : m_world(world), m_name(std::move(name)),
      m_meshAsset(meshAsset), m_outId(outId),
      m_idSlot(idSlot ? std::move(idSlot)
                      : std::make_shared<Scene::EntityId>(Scene::EntityId::Invalid()))
{
}

void CreateEntityCommand::Execute()
{
    const Scene::Entity entity = EditorState::CreateEntity(m_world, m_name, m_meshAsset);
    m_id = entity.GetId();
    *m_idSlot = m_id;
    if (m_outId)
    {
        *m_outId = m_id;
    }
}

void CreateEntityCommand::Undo()
{
    if (m_idSlot->IsValid())
    {
        EditorState::DeleteEntity(m_world, *m_idSlot);
    }
    else if (m_id.IsValid())
    {
        EditorState::DeleteEntity(m_world, m_id);
    }
    *m_idSlot = Scene::EntityId::Invalid();
    if (m_outId)
    {
        *m_outId = Scene::EntityId::Invalid();
    }
}

DeleteEntityCommand::DeleteEntityCommand(Scene::World& world, Scene::EntityId id,
    TrackedEntityId idSlot)
    : m_world(world), m_id(id),
      m_idSlot(idSlot ? std::move(idSlot)
                      : std::make_shared<Scene::EntityId>(id))
{
    if (!m_world.IsAlive(m_id))
    {
        return;
    }
    m_name = m_world.GetEntityName(m_id);
    if (const auto* transform = m_world.GetComponent<Scene::TransformComponent>(m_id))
    {
        m_transform = { transform->Position, transform->Rotation, transform->Scale };
    }
    if (const auto* mesh = m_world.GetComponent<Scene::MeshRendererComponent>(m_id))
    {
        m_meshAsset = mesh->MeshAsset;
        m_hasMesh = true;
    }
}

void DeleteEntityCommand::Execute()
{
    EditorState::DeleteEntity(m_world, *m_idSlot);
}

void DeleteEntityCommand::Undo()
{
    if (m_world.IsAlive(*m_idSlot))
    {
        return;
    }
    const Scene::Entity entity = EditorState::CreateEntity(
        m_world, m_name, m_hasMesh ? m_meshAsset : Resource::AssetId{});
    m_id = entity.GetId();
    *m_idSlot = m_id;
    if (auto* transform = m_world.GetComponent<Scene::TransformComponent>(entity.GetId()))
    {
        transform->Position = m_transform.Position;
        transform->Rotation = m_transform.Rotation;
        transform->Scale = m_transform.Scale;
        transform->RefreshLocal();
        transform->MarkDirty();
    }
}

SetTransformCommand::SetTransformCommand(Scene::World& world, Scene::EntityId id,
    EntityTransformSnapshot before, EntityTransformSnapshot after,
    TrackedEntityId idSlot)
    : m_world(world),
      m_idSlot(idSlot ? std::move(idSlot) : std::make_shared<Scene::EntityId>(id)),
      m_before(before), m_after(after)
{
}

void SetTransformCommand::Apply(const EntityTransformSnapshot& snapshot)
{
    if (auto* transform = m_world.GetComponent<Scene::TransformComponent>(*m_idSlot))
    {
        transform->UseCustomLocalMatrix = false;
        transform->Position = snapshot.Position;
        transform->Rotation = snapshot.Rotation;
        transform->Scale = snapshot.Scale;
        transform->RefreshLocal();
        transform->MarkDirty();
    }
}

void SetTransformCommand::Execute()
{
    Apply(m_after);
}

void SetTransformCommand::Undo()
{
    Apply(m_before);
}

SetEntityNameCommand::SetEntityNameCommand(Scene::World& world, Scene::EntityId id,
    std::string before, std::string after, TrackedEntityId idSlot)
    : m_world(world),
      m_idSlot(idSlot ? std::move(idSlot) : std::make_shared<Scene::EntityId>(id)),
      m_before(std::move(before)), m_after(std::move(after))
{
}

void SetEntityNameCommand::Execute()
{
    if (m_world.IsAlive(*m_idSlot))
    {
        m_world.SetEntityName(*m_idSlot, m_after);
    }
}

void SetEntityNameCommand::Undo()
{
    if (m_world.IsAlive(*m_idSlot))
    {
        m_world.SetEntityName(*m_idSlot, m_before);
    }
}

} // namespace Aether::Editor
