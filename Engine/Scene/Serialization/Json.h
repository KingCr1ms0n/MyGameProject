#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace Aether::Scene::Serialization
{

// Minimal self-contained JSON value for scene serialization. Deterministic
// key order (std::map) and strict UTF-8/escape handling for authored files.
class JsonValue
{
public:
    enum class Type : uint8_t { Null, Bool, Number, String, Array, Object };

    JsonValue() = default;
    explicit JsonValue(bool value) : m_type(Type::Bool), m_bool(value) {}
    explicit JsonValue(double value) : m_type(Type::Number), m_number(value) {}
    explicit JsonValue(std::string value) : m_type(Type::String), m_string(std::move(value)) {}
    explicit JsonValue(const char* value) : m_type(Type::String), m_string(value) {}

    static JsonValue Array() { JsonValue v; v.m_type = Type::Array; return v; }
    static JsonValue Object() { JsonValue v; v.m_type = Type::Object; return v; }

    Type GetType() const noexcept { return m_type; }
    bool IsNull() const noexcept { return m_type == Type::Null; }
    bool IsBool() const noexcept { return m_type == Type::Bool; }
    bool IsNumber() const noexcept { return m_type == Type::Number; }
    bool IsString() const noexcept { return m_type == Type::String; }
    bool IsArray() const noexcept { return m_type == Type::Array; }
    bool IsObject() const noexcept { return m_type == Type::Object; }

    bool AsBool(bool fallback = false) const noexcept { return IsBool() ? m_bool : fallback; }
    float AsFloat(float fallback = 0.0f) const noexcept
    {
        return IsNumber() ? static_cast<float>(m_number) : fallback;
    }
    double AsDouble(double fallback = 0.0) const noexcept
    {
        return IsNumber() ? m_number : fallback;
    }
    int32_t AsInt(int32_t fallback = 0) const noexcept
    {
        return IsNumber() ? static_cast<int32_t>(m_number) : fallback;
    }
    uint32_t AsUInt(uint32_t fallback = 0) const noexcept
    {
        return IsNumber() && m_number >= 0 ? static_cast<uint32_t>(m_number) : fallback;
    }
    const std::string& AsString() const noexcept;

    const JsonValue* Find(std::string_view key) const noexcept;
    JsonValue& operator[](std::string key);
    void PushBack(JsonValue value);
    std::size_t Size() const noexcept;
    const std::vector<JsonValue>& GetArray() const noexcept { return m_array; }
    const std::map<std::string, JsonValue>& GetObject() const noexcept { return m_object; }

    static bool Parse(std::string_view text, JsonValue& out, std::string& error);
    std::string Dump(int indent = 2) const;

private:
    Type m_type = Type::Null;
    bool m_bool = false;
    double m_number = 0.0;
    std::string m_string;
    std::vector<JsonValue> m_array;
    std::map<std::string, JsonValue> m_object;
};

} // namespace Aether::Scene::Serialization
