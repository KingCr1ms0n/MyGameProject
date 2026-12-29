#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>

#include "Core/Math/Vector3.h"

namespace Aether::Gameplay
{

// OW-018 behavior tree execution status.
enum class BtStatus : uint8_t { Success = 0, Failure = 1, Running = 2 };

// Typed blackboard value shared by all nodes of one NPC.
class BlackboardValue
{
public:
    enum class Type : uint8_t { Empty = 0, Bool, Float, Int, Vector3, String };

    BlackboardValue() = default;
    BlackboardValue(bool v) : m_type(Type::Bool), m_bool(v) {}
    BlackboardValue(float v) : m_type(Type::Float), m_float(v) {}
    BlackboardValue(int32_t v) : m_type(Type::Int), m_int(v) {}
    BlackboardValue(const Math::Vector3& v) : m_type(Type::Vector3), m_vector(v) {}
    BlackboardValue(const char* v) : m_type(Type::String), m_string(v ? v : "") {}
    BlackboardValue(std::string v) : m_type(Type::String), m_string(std::move(v)) {}

    Type GetType() const noexcept { return m_type; }
    bool AsBool(bool fallback = false) const noexcept { return m_type == Type::Bool ? m_bool : fallback; }
    float AsFloat(float fallback = 0.0f) const noexcept { return m_type == Type::Float ? m_float : fallback; }
    int32_t AsInt(int32_t fallback = 0) const noexcept { return m_type == Type::Int ? m_int : fallback; }
    const Math::Vector3& AsVector3() const noexcept { return m_vector; }
    const std::string& AsString() const noexcept { return m_string; }

private:
    Type m_type = Type::Empty;
    bool m_bool = false;
    float m_float = 0.0f;
    int32_t m_int = 0;
    Math::Vector3 m_vector{};
    std::string m_string;
};

class Blackboard
{
public:
    void Set(std::string key, BlackboardValue value)
    {
        m_values[std::move(key)] = std::move(value);
    }
    bool Has(std::string_view key) const noexcept
    {
        return m_values.find(std::string(key)) != m_values.end();
    }
    void Erase(std::string_view key) noexcept
    {
        m_values.erase(std::string(key));
    }
    void Clear() noexcept { m_values.clear(); }
    const BlackboardValue* Get(std::string_view key) const noexcept
    {
        const auto it = m_values.find(std::string(key));
        return it != m_values.end() ? &it->second : nullptr;
    }

    bool GetBool(std::string_view key, bool fallback = false) const noexcept
    {
        const auto* value = Get(key);
        return value ? value->AsBool(fallback) : fallback;
    }
    float GetFloat(std::string_view key, float fallback = 0.0f) const noexcept
    {
        const auto* value = Get(key);
        return value ? value->AsFloat(fallback) : fallback;
    }
    int32_t GetInt(std::string_view key, int32_t fallback = 0) const noexcept
    {
        const auto* value = Get(key);
        return value ? value->AsInt(fallback) : fallback;
    }
    Math::Vector3 GetVector3(std::string_view key,
        const Math::Vector3& fallback = {}) const noexcept
    {
        const auto* value = Get(key);
        return value && value->GetType() == BlackboardValue::Type::Vector3
            ? value->AsVector3() : fallback;
    }
    std::string GetString(std::string_view key,
        std::string fallback = {}) const noexcept
    {
        const auto* value = Get(key);
        return value && value->GetType() == BlackboardValue::Type::String
            ? value->AsString() : std::move(fallback);
    }

    std::size_t GetSize() const noexcept { return m_values.size(); }

private:
    std::unordered_map<std::string, BlackboardValue> m_values;
};

// Standard blackboard keys used by OW-018 built-in actions and scripts.
namespace NpcKeys
{
    constexpr const char* TargetPosition = "target_position";
    constexpr const char* LastKnownTarget = "last_known_target";
    constexpr const char* TargetNpcId = "target_npc_id";
    constexpr const char* HasTarget = "has_target";
    constexpr const char* TargetVisible = "target_visible";
    constexpr const char* GoalPosition = "goal_position";
    constexpr const char* PatrolIndex = "patrol_index";
    constexpr const char* WaitRemaining = "wait_remaining";
    constexpr const char* ItemCount = "item_count";
    constexpr const char* GroupRole = "group_role";
    constexpr const char* SoundPosition = "sound_position";
    constexpr const char* SoundRadius = "sound_radius";
    constexpr const char* BehaviorRevision = "behavior_revision";
} // namespace NpcKeys

} // namespace Aether::Gameplay
