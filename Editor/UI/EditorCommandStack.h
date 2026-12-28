#pragma once

#include <algorithm>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "Core/Math/Vector3.h"
#include "Resource/Asset/AssetId.h"
#include "Scene/EntityId.h"
#include "Scene/World.h"

namespace Aether::Editor
{

// Reversible editor operation. Execute() is called once on push and again on
// Redo(); Undo() must restore the state captured before Execute().
class EditorCommand
{
public:
    virtual ~EditorCommand() = default;
    virtual void Execute() = 0;
    virtual void Undo() = 0;
    virtual std::string GetName() const = 0;
};

using EditorCommandPtr = std::unique_ptr<EditorCommand>;

class EditorCommandStack
{
public:
    void Execute(EditorCommandPtr command);
    bool Undo();
    bool Redo();
    void Clear() noexcept;

    bool CanUndo() const noexcept { return !m_undo.empty(); }
    bool CanRedo() const noexcept { return !m_redo.empty(); }
    std::size_t GetUndoCount() const noexcept { return m_undo.size(); }
    std::size_t GetRedoCount() const noexcept { return m_redo.size(); }
    std::string GetUndoName() const;
    std::string GetRedoName() const;
    void SetMaxDepth(std::size_t depth) noexcept { m_maxDepth = std::max<std::size_t>(1, depth); }

private:
    std::vector<EditorCommandPtr> m_undo;
    std::vector<EditorCommandPtr> m_redo;
    std::size_t m_maxDepth = 128;
};

struct EntityTransformSnapshot
{
    Math::Vector3 Position{};
    Math::Vector3 Rotation{};
    Math::Vector3 Scale = Math::Vector3::One();
};

// Slot-map entity IDs are not reused after destruction, so commands that
// create/delete the same entity share a tracked ID slot. Undo of a delete
// updates the slot with the recreated ID, keeping undo/redo chains consistent.
using TrackedEntityId = std::shared_ptr<Scene::EntityId>;

class CreateEntityCommand final : public EditorCommand
{
public:
    CreateEntityCommand(Scene::World& world, std::string name,
        Resource::AssetId meshAsset = {}, Scene::EntityId* outId = nullptr,
        TrackedEntityId idSlot = nullptr);
    void Execute() override;
    void Undo() override;
    std::string GetName() const override { return "Create Entity"; }
    Scene::EntityId GetEntityId() const noexcept { return m_id; }
    TrackedEntityId GetTrackedIdSlot() const noexcept { return m_idSlot; }

private:
    Scene::World& m_world;
    std::string m_name;
    Resource::AssetId m_meshAsset;
    Scene::EntityId* m_outId;
    Scene::EntityId m_id = Scene::EntityId::Invalid();
    TrackedEntityId m_idSlot;
};

class DeleteEntityCommand final : public EditorCommand
{
public:
    DeleteEntityCommand(Scene::World& world, Scene::EntityId id,
        TrackedEntityId idSlot = nullptr);
    void Execute() override;
    void Undo() override;
    std::string GetName() const override { return "Delete Entity"; }

private:
    Scene::World& m_world;
    Scene::EntityId m_id;
    TrackedEntityId m_idSlot;
    std::string m_name;
    EntityTransformSnapshot m_transform;
    Resource::AssetId m_meshAsset;
    bool m_hasMesh = false;
};

class SetTransformCommand final : public EditorCommand
{
public:
    SetTransformCommand(Scene::World& world, Scene::EntityId id,
        EntityTransformSnapshot before, EntityTransformSnapshot after,
        TrackedEntityId idSlot = nullptr);
    void Execute() override;
    void Undo() override;
    std::string GetName() const override { return "Set Transform"; }

private:
    void Apply(const EntityTransformSnapshot& snapshot);
    Scene::World& m_world;
    TrackedEntityId m_idSlot;
    EntityTransformSnapshot m_before;
    EntityTransformSnapshot m_after;
};

class SetEntityNameCommand final : public EditorCommand
{
public:
    SetEntityNameCommand(Scene::World& world, Scene::EntityId id,
        std::string before, std::string after,
        TrackedEntityId idSlot = nullptr);
    void Execute() override;
    void Undo() override;
    std::string GetName() const override { return "Rename Entity"; }

private:
    Scene::World& m_world;
    TrackedEntityId m_idSlot;
    std::string m_before;
    std::string m_after;
};

} // namespace Aether::Editor
