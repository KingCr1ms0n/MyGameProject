#include "Gameplay/AI/BehaviorTree.h"

#include <algorithm>
#include <utility>

#include "Scene/Serialization/Json.h"

namespace Aether::Gameplay
{

using JsonValue = Scene::Serialization::JsonValue;

BtSequenceNode::BtSequenceNode(std::vector<std::shared_ptr<BtNode>> children)
    : m_children(std::move(children))
{
}

BtStatus BtSequenceNode::Tick(BtContext& ctx)
{
    for (; m_activeChild < m_children.size(); ++m_activeChild)
    {
        const BtStatus status = m_children[m_activeChild]->Tick(ctx);
        if (status == BtStatus::Running)
        {
            return BtStatus::Running;
        }
        if (status == BtStatus::Failure)
        {
            Reset();
            return BtStatus::Failure;
        }
    }
    Reset();
    return BtStatus::Success;
}

void BtSequenceNode::Reset() noexcept
{
    m_activeChild = 0;
    for (auto& child : m_children)
    {
        child->Reset();
    }
}

BtSelectorNode::BtSelectorNode(std::vector<std::shared_ptr<BtNode>> children)
    : m_children(std::move(children))
{
}

BtStatus BtSelectorNode::Tick(BtContext& ctx)
{
    for (; m_activeChild < m_children.size(); ++m_activeChild)
    {
        const BtStatus status = m_children[m_activeChild]->Tick(ctx);
        if (status == BtStatus::Running)
        {
            return BtStatus::Running;
        }
        if (status == BtStatus::Success)
        {
            Reset();
            return BtStatus::Success;
        }
    }
    Reset();
    return BtStatus::Failure;
}

void BtSelectorNode::Reset() noexcept
{
    m_activeChild = 0;
    for (auto& child : m_children)
    {
        child->Reset();
    }
}

BtParallelNode::BtParallelNode(std::vector<std::shared_ptr<BtNode>> children,
    bool requireAllSuccess, bool failOnAny)
    : m_children(std::move(children)),
      m_requireAllSuccess(requireAllSuccess),
      m_failOnAny(failOnAny)
{
}

BtStatus BtParallelNode::Tick(BtContext& ctx)
{
    uint32_t succeeded = 0;
    uint32_t failed = 0;
    for (auto& child : m_children)
    {
        const BtStatus status = child->Tick(ctx);
        if (status == BtStatus::Success) ++succeeded;
        else if (status == BtStatus::Failure) ++failed;
    }
    if (m_failOnAny && failed > 0)
    {
        Reset();
        return BtStatus::Failure;
    }
    const bool enough = m_requireAllSuccess
        ? succeeded == m_children.size()
        : succeeded > 0;
    if (enough)
    {
        Reset();
        return BtStatus::Success;
    }
    if (failed == m_children.size())
    {
        Reset();
        return BtStatus::Failure;
    }
    return BtStatus::Running;
}

void BtParallelNode::Reset() noexcept
{
    for (auto& child : m_children)
    {
        child->Reset();
    }
}

BtInverterNode::BtInverterNode(std::shared_ptr<BtNode> child)
    : m_child(std::move(child))
{
}

BtStatus BtInverterNode::Tick(BtContext& ctx)
{
    if (!m_child) return BtStatus::Failure;
    const BtStatus status = m_child->Tick(ctx);
    if (status == BtStatus::Success) return BtStatus::Failure;
    if (status == BtStatus::Failure) return BtStatus::Success;
    return BtStatus::Running;
}

void BtInverterNode::Reset() noexcept
{
    if (m_child) m_child->Reset();
}

BtCooldownNode::BtCooldownNode(std::shared_ptr<BtNode> child, float seconds)
    : BtNode("cooldown:" + std::to_string(seconds)),
      m_child(std::move(child)), m_seconds(std::max(0.0f, seconds))
{
}

BtStatus BtCooldownNode::Tick(BtContext& ctx)
{
    if (!m_child) return BtStatus::Failure;
    const std::string key = "__cooldown:" + GetName();
    const double readyAt = ctx.Board.GetFloat(key, 0.0f);
    if (ctx.ElapsedTime < readyAt)
    {
        return BtStatus::Failure;
    }
    const BtStatus status = m_child->Tick(ctx);
    if (status != BtStatus::Running)
    {
        ctx.Board.Set(key, static_cast<float>(ctx.ElapsedTime + m_seconds));
        m_child->Reset();
    }
    return status;
}

void BtCooldownNode::Reset() noexcept
{
    if (m_child) m_child->Reset();
}

BtConditionNode::BtConditionNode(std::string condition)
    : BtNode("condition:" + condition), m_condition(std::move(condition))
{
}

BtStatus BtConditionNode::Tick(BtContext& ctx)
{
    return ctx.Host.EvaluateCondition(m_condition, ctx)
        ? BtStatus::Success : BtStatus::Failure;
}

BtActionNode::BtActionNode(std::string action)
    : BtNode("action:" + action), m_action(std::move(action))
{
}

BtStatus BtActionNode::Tick(BtContext& ctx)
{
    return ctx.Host.ExecuteAction(m_action, ctx);
}

BehaviorTree::BehaviorTree(std::string name, std::shared_ptr<BtNode> root, uint64_t revision)
    : m_name(std::move(name)), m_root(std::move(root)), m_revision(revision)
{
}

BtStatus BehaviorTree::Tick(BtContext& ctx)
{
    ++m_tickCount;
    if (!m_root)
    {
        m_lastStatus = BtStatus::Failure;
        return m_lastStatus;
    }
    // Composite nodes reset their own cursors on completion/failure; stateful
    // decorators (e.g. cooldown) keep their state across ticks until Reset().
    const BtStatus status = m_root->Tick(ctx);
    m_lastStatus = status;
    return status;
}

void BehaviorTree::Reset() noexcept
{
    if (m_root) m_root->Reset();
    m_lastStatus = BtStatus::Failure;
}

std::shared_ptr<BtNode> BehaviorTreeLibrary::ParseNode(
    const JsonValue& json, int depth, std::string& error)
{
    if (depth > 32)
    {
        error = "behavior tree exceeds maximum nesting depth";
        return nullptr;
    }
    if (!json.IsObject())
    {
        error = "behavior tree node must be a JSON object";
        return nullptr;
    }
    const JsonValue* type = json.Find("type");
    if (!type || !type->IsString())
    {
        error = "behavior tree node requires a string 'type'";
        return nullptr;
    }
    const std::string& kind = type->AsString();
    const auto childrenJson = json.Find("children");
    const auto childJson = json.Find("child");

    if (kind == "sequence" || kind == "selector" || kind == "parallel")
    {
        std::vector<std::shared_ptr<BtNode>> children;
        if (childrenJson && childrenJson->IsArray())
        {
            for (const JsonValue& child : childrenJson->GetArray())
            {
                auto parsed = ParseNode(child, depth + 1, error);
                if (!parsed) return nullptr;
                children.push_back(std::move(parsed));
            }
        }
        if (kind == "sequence") return std::make_shared<BtSequenceNode>(std::move(children));
        if (kind == "selector") return std::make_shared<BtSelectorNode>(std::move(children));
        const bool requireAll = json.Find("requireAll")
            ? json.Find("requireAll")->AsBool(false) : false;
        const bool failOnAny = json.Find("failOnAny")
            ? json.Find("failOnAny")->AsBool(true) : true;
        return std::make_shared<BtParallelNode>(std::move(children), requireAll, failOnAny);
    }

    if (kind == "inverter" || kind == "cooldown")
    {
        if (!childJson || !childJson->IsObject())
        {
            error = "'" + kind + "' node requires a 'child' object";
            return nullptr;
        }
        auto child = ParseNode(*childJson, depth + 1, error);
        if (!child) return nullptr;
        if (kind == "inverter") return std::make_shared<BtInverterNode>(std::move(child));
        const float seconds = json.Find("seconds")
            ? json.Find("seconds")->AsFloat(0.0f) : 0.0f;
        return std::make_shared<BtCooldownNode>(std::move(child), seconds);
    }

    if (kind == "condition" || kind == "action")
    {
        const JsonValue* name = json.Find("name");
        if (!name || !name->IsString() || name->AsString().empty())
        {
            error = "'" + kind + "' node requires a non-empty 'name'";
            return nullptr;
        }
        if (kind == "condition") return std::make_shared<BtConditionNode>(name->AsString());
        return std::make_shared<BtActionNode>(name->AsString());
    }

    error = "unknown behavior tree node type '" + kind + "'";
    return nullptr;
}

bool BehaviorTreeLibrary::Define(std::string name, std::string_view specJson, std::string& error)
{
    if (name.empty())
    {
        error = "behavior tree name cannot be empty";
        return false;
    }
    JsonValue json;
    if (!JsonValue::Parse(specJson, json, error))
    {
        return false;
    }
    auto root = ParseNode(json, 0, error);
    if (!root) return false;
    return Define(std::move(name), std::move(root));
}

bool BehaviorTreeLibrary::Define(std::string name, std::shared_ptr<BtNode> root)
{
    if (name.empty() || !root) return false;
    const uint64_t revision = m_nextRevision++;
    auto tree = std::make_shared<BehaviorTree>(name, std::move(root), revision);
    m_trees[name] = std::move(tree);
    return true;
}

bool BehaviorTreeLibrary::Remove(std::string_view name) noexcept
{
    return m_trees.erase(std::string(name)) > 0;
}

std::shared_ptr<BehaviorTree> BehaviorTreeLibrary::Get(std::string_view name) const noexcept
{
    const auto it = m_trees.find(std::string(name));
    return it != m_trees.end() ? it->second : nullptr;
}

uint64_t BehaviorTreeLibrary::GetRevision(std::string_view name) const noexcept
{
    const auto tree = Get(name);
    return tree ? tree->GetRevision() : 0;
}

std::vector<std::string> BehaviorTreeLibrary::GetNames() const
{
    std::vector<std::string> names;
    names.reserve(m_trees.size());
    for (const auto& [name, tree] : m_trees)
    {
        names.push_back(name);
    }
    return names;
}

void BehaviorTreeLibrary::Clear() noexcept
{
    m_trees.clear();
}

} // namespace Aether::Gameplay
