#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>

namespace Aether::Animation
{

// Named float parameters driving state-machine transitions and blend trees.
class AnimationParameters
{
public:
    bool Set(const std::string& name, float value)
    {
        if (name.empty()) return false;
        m_values[name] = value;
        return true;
    }

    bool Has(const std::string& name) const noexcept
    {
        return m_values.find(name) != m_values.end();
    }

    float Get(const std::string& name, float fallback = 0.0f) const noexcept
    {
        const auto it = m_values.find(name);
        return it == m_values.end() ? fallback : it->second;
    }

    void Clear() noexcept { m_values.clear(); }
    std::size_t GetCount() const noexcept { return m_values.size(); }

    const std::unordered_map<std::string, float>& GetAll() const noexcept { return m_values; }

private:
    std::unordered_map<std::string, float> m_values;
};

enum class ParameterConditionOp : uint32_t
{
    Greater,
    GreaterEqual,
    Less,
    LessEqual,
    Equal,
    NotEqual
};

struct TransitionCondition
{
    std::string ParameterName;
    ParameterConditionOp Op = ParameterConditionOp::Greater;
    float Threshold = 0.0f;
    float Tolerance = 1e-4f;

    bool Evaluate(const AnimationParameters& parameters) const noexcept
    {
        const float value = parameters.Get(ParameterName, 0.0f);
        switch (Op)
        {
        case ParameterConditionOp::Greater:      return value > Threshold;
        case ParameterConditionOp::GreaterEqual: return value >= Threshold - Tolerance;
        case ParameterConditionOp::Less:         return value < Threshold;
        case ParameterConditionOp::LessEqual:    return value <= Threshold + Tolerance;
        case ParameterConditionOp::Equal:        return std::fabs(value - Threshold) <= Tolerance;
        case ParameterConditionOp::NotEqual:     return std::fabs(value - Threshold) > Tolerance;
        default:                                 return false;
        }
    }
};

} // namespace Aether::Animation
