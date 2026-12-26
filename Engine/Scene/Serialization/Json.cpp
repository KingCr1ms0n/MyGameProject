#include "Scene/Serialization/Json.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace Aether::Scene::Serialization
{

namespace
{

const std::string& EmptyString() noexcept
{
    static const std::string empty;
    return empty;
}

class Parser
{
public:
    Parser(std::string_view text, std::string& error) : m_text(text), m_error(error) {}

    bool Parse(JsonValue& out)
    {
        SkipWhitespace();
        if (!ParseValue(out, 0))
        {
            return false;
        }
        SkipWhitespace();
        if (m_pos != m_text.size())
        {
            return Fail("Unexpected trailing characters");
        }
        return true;
    }

private:
    bool Fail(const char* message)
    {
        if (m_error.empty())
        {
            char buffer[128];
            std::snprintf(buffer, sizeof(buffer), "%s at offset %zu", message, m_pos);
            m_error = buffer;
        }
        return false;
    }

    void SkipWhitespace()
    {
        while (m_pos < m_text.size())
        {
            const char c = m_text[m_pos];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
            {
                ++m_pos;
            }
            else
            {
                break;
            }
        }
    }

    bool Consume(char expected)
    {
        SkipWhitespace();
        if (m_pos >= m_text.size() || m_text[m_pos] != expected)
        {
            return false;
        }
        ++m_pos;
        return true;
    }

    bool ParseLiteral(std::string_view literal, JsonValue& out)
    {
        if (m_text.substr(m_pos, literal.size()) != literal)
        {
            return false;
        }
        m_pos += literal.size();
        out = JsonValue(literal == "true");
        return true;
    }

    bool ParseString(std::string& out)
    {
        if (!Consume('"')) return false;
        out.clear();
        while (m_pos < m_text.size())
        {
            const unsigned char c = static_cast<unsigned char>(m_text[m_pos++]);
            if (c == '"') return true;
            if (c < 0x20) return Fail("Unescaped control character in string");
            if (c != '\\')
            {
                out.push_back(static_cast<char>(c));
                continue;
            }
            if (m_pos >= m_text.size()) return Fail("Truncated escape sequence");
            const char escape = m_text[m_pos++];
            switch (escape)
            {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u':
            {
                if (m_pos + 4 > m_text.size()) return Fail("Truncated unicode escape");
                uint32_t code = 0;
                for (int i = 0; i < 4; ++i)
                {
                    const char hex = m_text[m_pos++];
                    code <<= 4;
                    if (hex >= '0' && hex <= '9') code |= static_cast<uint32_t>(hex - '0');
                    else if (hex >= 'a' && hex <= 'f') code |= static_cast<uint32_t>(hex - 'a' + 10);
                    else if (hex >= 'A' && hex <= 'F') code |= static_cast<uint32_t>(hex - 'A' + 10);
                    else return Fail("Invalid unicode escape");
                }
                AppendUtf8(out, code);
                break;
            }
            default: return Fail("Invalid escape sequence");
            }
        }
        return Fail("Unterminated string");
    }

    static void AppendUtf8(std::string& out, uint32_t code)
    {
        if (code <= 0x7F)
        {
            out.push_back(static_cast<char>(code));
        }
        else if (code <= 0x7FF)
        {
            out.push_back(static_cast<char>(0xC0 | (code >> 6)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        }
        else
        {
            out.push_back(static_cast<char>(0xE0 | (code >> 12)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        }
    }

    bool ParseNumber(JsonValue& out)
    {
        const std::size_t start = m_pos;
        if (m_pos < m_text.size() && m_text[m_pos] == '-') ++m_pos;
        if (m_pos >= m_text.size()) return Fail("Invalid number");
        if (m_text[m_pos] == '0')
        {
            ++m_pos;
        }
        else if (m_text[m_pos] >= '1' && m_text[m_pos] <= '9')
        {
            while (m_pos < m_text.size() && std::isdigit(static_cast<unsigned char>(m_text[m_pos]))) ++m_pos;
        }
        else
        {
            return Fail("Invalid number");
        }
        if (m_pos < m_text.size() && m_text[m_pos] == '.')
        {
            ++m_pos;
            if (m_pos >= m_text.size() || !std::isdigit(static_cast<unsigned char>(m_text[m_pos])))
            {
                return Fail("Invalid fraction");
            }
            while (m_pos < m_text.size() && std::isdigit(static_cast<unsigned char>(m_text[m_pos]))) ++m_pos;
        }
        if (m_pos < m_text.size() && (m_text[m_pos] == 'e' || m_text[m_pos] == 'E'))
        {
            ++m_pos;
            if (m_pos < m_text.size() && (m_text[m_pos] == '+' || m_text[m_pos] == '-')) ++m_pos;
            if (m_pos >= m_text.size() || !std::isdigit(static_cast<unsigned char>(m_text[m_pos])))
            {
                return Fail("Invalid exponent");
            }
            while (m_pos < m_text.size() && std::isdigit(static_cast<unsigned char>(m_text[m_pos]))) ++m_pos;
        }
        const std::string token(m_text.substr(start, m_pos - start));
        char* end = nullptr;
        const double value = std::strtod(token.c_str(), &end);
        if (end != token.c_str() + token.size() || !std::isfinite(value))
        {
            return Fail("Number out of range");
        }
        out = JsonValue(value);
        return true;
    }

    bool ParseValue(JsonValue& out, int depth)
    {
        if (depth > 64) return Fail("Maximum nesting depth exceeded");
        SkipWhitespace();
        if (m_pos >= m_text.size()) return Fail("Unexpected end of input");
        const char c = m_text[m_pos];
        if (c == '{')
        {
            ++m_pos;
            JsonValue object = JsonValue::Object();
            if (Consume('}')) { out = std::move(object); return true; }
            while (true)
            {
                std::string key;
                if (!ParseString(key)) return false;
                if (!Consume(':')) return Fail("Expected ':' after object key");
                JsonValue value;
                if (!ParseValue(value, depth + 1)) return false;
                object[key] = std::move(value);
                if (Consume('}')) break;
                if (!Consume(',')) return Fail("Expected ',' or '}' in object");
            }
            out = std::move(object);
            return true;
        }
        if (c == '[')
        {
            ++m_pos;
            JsonValue array = JsonValue::Array();
            if (Consume(']')) { out = std::move(array); return true; }
            while (true)
            {
                JsonValue value;
                if (!ParseValue(value, depth + 1)) return false;
                array.PushBack(std::move(value));
                if (Consume(']')) break;
                if (!Consume(',')) return Fail("Expected ',' or ']' in array");
            }
            out = std::move(array);
            return true;
        }
        if (c == '"')
        {
            std::string text;
            if (!ParseString(text)) return false;
            out = JsonValue(std::move(text));
            return true;
        }
        if (c == 't') return ParseLiteral("true", out);
        if (c == 'f') return ParseLiteral("false", out);
        if (c == 'n')
        {
            if (m_text.substr(m_pos, 4) != "null") return Fail("Invalid literal");
            m_pos += 4;
            out = JsonValue();
            return true;
        }
        return ParseNumber(out);
    }

    std::string_view m_text;
    std::string& m_error;
    std::size_t m_pos = 0;
};

void EscapeString(const std::string& input, std::string& out)
{
    out.push_back('"');
    for (unsigned char c : input)
    {
        switch (c)
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20)
            {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(c));
                out += buffer;
            }
            else
            {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    out.push_back('"');
}

void DumpValue(const JsonValue& value, int indent, int level, std::string& out)
{
    switch (value.GetType())
    {
    case JsonValue::Type::Null: out += "null"; break;
    case JsonValue::Type::Bool: out += value.AsBool() ? "true" : "false"; break;
    case JsonValue::Type::Number:
    {
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), "%.9g", value.AsDouble());
        out += buffer;
        break;
    }
    case JsonValue::Type::String:
        EscapeString(value.AsString(), out);
        break;
    case JsonValue::Type::Array:
    {
        const auto& items = value.GetArray();
        if (items.empty()) { out += "[]"; break; }
        out += '[';
        for (std::size_t i = 0; i < items.size(); ++i)
        {
            out += (indent > 0) ? '\n' : ' ';
            if (indent > 0) out.append(static_cast<std::size_t>(indent * (level + 1)), ' ');
            DumpValue(items[i], indent, level + 1, out);
            if (i + 1 < items.size()) out += ',';
        }
        out += (indent > 0) ? '\n' : ' ';
        if (indent > 0) out.append(static_cast<std::size_t>(indent * level), ' ');
        out += ']';
        break;
    }
    case JsonValue::Type::Object:
    {
        const auto& items = value.GetObject();
        if (items.empty()) { out += "{}"; break; }
        out += '{';
        std::size_t index = 0;
        for (const auto& pair : items)
        {
            out += (indent > 0) ? '\n' : ' ';
            if (indent > 0) out.append(static_cast<std::size_t>(indent * (level + 1)), ' ');
            EscapeString(pair.first, out);
            out += ':';
            out += (indent > 0) ? ' ' : ' ';
            DumpValue(pair.second, indent, level + 1, out);
            if (++index < items.size()) out += ',';
        }
        out += (indent > 0) ? '\n' : ' ';
        if (indent > 0) out.append(static_cast<std::size_t>(indent * level), ' ');
        out += '}';
        break;
    }
    }
}

} // namespace

const std::string& JsonValue::AsString() const noexcept
{
    return IsString() ? m_string : EmptyString();
}

const JsonValue* JsonValue::Find(std::string_view key) const noexcept
{
    if (!IsObject()) return nullptr;
    const auto it = m_object.find(std::string(key));
    return it == m_object.end() ? nullptr : &it->second;
}

JsonValue& JsonValue::operator[](std::string key)
{
    m_type = Type::Object;
    return m_object[std::move(key)];
}

void JsonValue::PushBack(JsonValue value)
{
    m_type = Type::Array;
    m_array.push_back(std::move(value));
}

std::size_t JsonValue::Size() const noexcept
{
    if (IsArray()) return m_array.size();
    if (IsObject()) return m_object.size();
    return 0;
}

bool JsonValue::Parse(std::string_view text, JsonValue& out, std::string& error)
{
    error.clear();
    Parser parser(text, error);
    if (!parser.Parse(out))
    {
        if (error.empty())
        {
            error = "Invalid JSON";
        }
        return false;
    }
    return true;
}

std::string JsonValue::Dump(int indent) const
{
    std::string out;
    DumpValue(*this, indent < 0 ? 0 : indent, 0, out);
    return out;
}

} // namespace Aether::Scene::Serialization
