#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "Core/Math/Vector3.h"
#include "Gameplay/AI/BehaviorTreeTypes.h"
#include "Scene/Component/NpcComponent.h"
#include "Scene/Serialization/Json.h"

namespace Aether::Gameplay
{

struct BtContext;

// Host services invoked by condition/action leaves. Implemented by NpcSystem
// so behavior trees stay declarative and Lua scripts can author new trees from
// built-in conditions/actions without linking gameplay code into Scripting.
class INpcBehaviorHost
{
public:
    virtual ~INpcBehaviorHost() = default;
    virtual bool EvaluateCondition(std::string_view name, const BtContext& ctx) const = 0;
    virtual BtStatus ExecuteAction(std::string_view name, BtContext& ctx) = 0;
};

struct BtContext
{
    uint32_t NpcId = 0;
    float DeltaTime = 0.0f;
    double ElapsedTime = 0.0;
    Math::Vector3 Position{};
    Scene::NpcComponent& Component;
    Blackboard& Board;
    INpcBehaviorHost& Host;
};

class BtNode
{
public:
    explicit BtNode(std::string name = {}) : m_name(std::move(name)) {}
    virtual ~BtNode() = default;
    BtNode(const BtNode&) = delete;
    BtNode& operator=(const BtNode&) = delete;

    virtual BtStatus Tick(BtContext& ctx) = 0;
    virtual void Reset() noexcept = 0;
    const std::string& GetName() const noexcept { return m_name; }

private:
    std::string m_name;
};

class BtSequenceNode final : public BtNode
{
public:
    explicit BtSequenceNode(std::vector<std::shared_ptr<BtNode>> children);
    BtStatus Tick(BtContext& ctx) override;
    void Reset() noexcept override;
    const std::vector<std::shared_ptr<BtNode>>& GetChildren() const noexcept { return m_children; }

private:
    std::vector<std::shared_ptr<BtNode>> m_children;
    std::size_t m_activeChild = 0;
};

class BtSelectorNode final : public BtNode
{
public:
    explicit BtSelectorNode(std::vector<std::shared_ptr<BtNode>> children);
    BtStatus Tick(BtContext& ctx) override;
    void Reset() noexcept override;
    const std::vector<std::shared_ptr<BtNode>>& GetChildren() const noexcept { return m_children; }

private:
    std::vector<std::shared_ptr<BtNode>> m_children;
    std::size_t m_activeChild = 0;
};

class BtParallelNode final : public BtNode
{
public:
    BtParallelNode(std::vector<std::shared_ptr<BtNode>> children,
        bool requireAllSuccess = false, bool failOnAny = true);
    BtStatus Tick(BtContext& ctx) override;
    void Reset() noexcept override;
    const std::vector<std::shared_ptr<BtNode>>& GetChildren() const noexcept { return m_children; }

private:
    std::vector<std::shared_ptr<BtNode>> m_children;
    bool m_requireAllSuccess = false;
    bool m_failOnAny = true;
};

class BtInverterNode final : public BtNode
{
public:
    explicit BtInverterNode(std::shared_ptr<BtNode> child);
    BtStatus Tick(BtContext& ctx) override;
    void Reset() noexcept override;
    const std::shared_ptr<BtNode>& GetChild() const noexcept { return m_child; }

private:
    std::shared_ptr<BtNode> m_child;
};

class BtCooldownNode final : public BtNode
{
public:
    BtCooldownNode(std::shared_ptr<BtNode> child, float seconds);
    BtStatus Tick(BtContext& ctx) override;
    void Reset() noexcept override;
    const std::shared_ptr<BtNode>& GetChild() const noexcept { return m_child; }
    float GetSeconds() const noexcept { return m_seconds; }

private:
    std::shared_ptr<BtNode> m_child;
    float m_seconds = 0.0f;
};

class BtConditionNode final : public BtNode
{
public:
    explicit BtConditionNode(std::string condition);
    BtStatus Tick(BtContext& ctx) override;
    void Reset() noexcept override {}
    const std::string& GetCondition() const noexcept { return m_condition; }

private:
    std::string m_condition;
};

class BtActionNode final : public BtNode
{
public:
    explicit BtActionNode(std::string action);
    BtStatus Tick(BtContext& ctx) override;
    void Reset() noexcept override {}
    const std::string& GetAction() const noexcept { return m_action; }

private:
    std::string m_action;
};

class BehaviorTree
{
public:
    BehaviorTree(std::string name, std::shared_ptr<BtNode> root, uint64_t revision = 1);

    BtStatus Tick(BtContext& ctx);
    void Reset() noexcept;
    const std::string& GetName() const noexcept { return m_name; }
    uint64_t GetRevision() const noexcept { return m_revision; }
    const std::shared_ptr<BtNode>& GetRoot() const noexcept { return m_root; }
    uint32_t GetTickCount() const noexcept { return m_tickCount; }
    BtStatus GetLastStatus() const noexcept { return m_lastStatus; }

private:
    std::string m_name;
    std::shared_ptr<BtNode> m_root;
    uint64_t m_revision = 1;
    uint32_t m_tickCount = 0;
    BtStatus m_lastStatus = BtStatus::Failure;
};

// Named behavior tree registry. Agents hold shared_ptr<const BehaviorTree>,
// so Define() atomically replaces an existing name (hot reload) and already
// registered NPCs pick up the new revision without dangling references.
class BehaviorTreeLibrary
{
public:
    // Parses a JSON behavior spec and stores it under `name`. Re-defining an
    // existing name increments its revision (used for Lua hot reload).
    bool Define(std::string name, std::string_view specJson, std::string& error);
    bool Define(std::string name, std::shared_ptr<BtNode> root);
    bool Remove(std::string_view name) noexcept;
    std::shared_ptr<BehaviorTree> Get(std::string_view name) const noexcept;
    uint64_t GetRevision(std::string_view name) const noexcept;
    std::size_t GetDefinedCount() const noexcept { return m_trees.size(); }
    std::vector<std::string> GetNames() const;
    void Clear() noexcept;

private:
    static std::shared_ptr<BtNode> ParseNode(
        const Scene::Serialization::JsonValue& json, int depth, std::string& error);

    std::unordered_map<std::string, std::shared_ptr<BehaviorTree>> m_trees;
    uint64_t m_nextRevision = 1;
};

} // namespace Aether::Gameplay
