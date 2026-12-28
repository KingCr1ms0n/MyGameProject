#include "Core/Config/Config.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace Aether::Config
{

namespace
{

std::string Trim(std::string_view text)
{
    std::size_t first = 0;
    while (first < text.size() && std::isspace(static_cast<unsigned char>(text[first])))
    {
        ++first;
    }
    std::size_t last = text.size();
    while (last > first && std::isspace(static_cast<unsigned char>(text[last - 1])))
    {
        --last;
    }
    return std::string(text.substr(first, last - first));
}

std::string ToLower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

} // namespace

bool Config::LoadFromFile(const std::filesystem::path& path)
{
    std::ifstream file(path);
    if (!file)
    {
        return false;
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    LoadFromText(buffer.str());
    return true;
}

bool Config::SaveToFile(const std::filesystem::path& path) const
{
    if (path.has_parent_path())
    {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream file(path, std::ios::trunc);
    if (!file)
    {
        return false;
    }
    file << ToText();
    return static_cast<bool>(file);
}

void Config::LoadFromText(std::string_view text)
{
    std::istringstream stream{std::string(text)};
    std::string line;
    std::string section;
    while (std::getline(stream, line))
    {
        const std::string trimmed = Trim(line);
        if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';')
        {
            continue;
        }
        if (trimmed.front() == '[' && trimmed.back() == ']')
        {
            section = Trim(std::string_view(trimmed).substr(1, trimmed.size() - 2));
            continue;
        }
        const std::size_t equals = trimmed.find('=');
        if (equals == std::string::npos)
        {
            continue;
        }
        std::string key = Trim(std::string_view(trimmed).substr(0, equals));
        const std::string value = Trim(std::string_view(trimmed).substr(equals + 1));
        if (key.empty())
        {
            continue;
        }
        if (!section.empty())
        {
            key = section + "." + key;
        }
        m_values[std::move(key)] = value;
    }
}

std::string Config::ToText() const
{
    std::ostringstream stream;
    std::string currentSection;
    for (const auto& [key, value] : m_values)
    {
        const std::size_t dot = key.find('.');
        const std::string section = dot == std::string::npos ? "" : key.substr(0, dot);
        const std::string localKey = dot == std::string::npos ? key : key.substr(dot + 1);
        if (section != currentSection)
        {
            if (!currentSection.empty())
            {
                stream << '\n';
            }
            if (!section.empty())
            {
                stream << '[' << section << "]\n";
            }
            currentSection = section;
        }
        stream << localKey << '=' << value << '\n';
    }
    return stream.str();
}

void Config::Set(std::string key, std::string value)
{
    m_values[std::move(key)] = std::move(value);
}

bool Config::Has(std::string_view key) const
{
    return m_values.find(std::string(key)) != m_values.end();
}

bool Config::Remove(std::string_view key)
{
    return m_values.erase(std::string(key)) > 0;
}

void Config::Merge(const Config& other)
{
    for (const auto& [key, value] : other.m_values)
    {
        m_values[key] = value;
    }
}

void Config::Clear() noexcept
{
    m_values.clear();
}

std::string Config::GetString(std::string_view key, std::string fallback) const
{
    const auto it = m_values.find(std::string(key));
    return it == m_values.end() ? fallback : it->second;
}

int64_t Config::GetInt(std::string_view key, int64_t fallback) const
{
    const auto it = m_values.find(std::string(key));
    if (it == m_values.end())
    {
        return fallback;
    }
    int64_t result = 0;
    const auto [ptr, ec] = std::from_chars(
        it->second.data(), it->second.data() + it->second.size(), result);
    return ec == std::errc{} && ptr == it->second.data() + it->second.size()
        ? result : fallback;
}

float Config::GetFloat(std::string_view key, float fallback) const
{
    const auto it = m_values.find(std::string(key));
    if (it == m_values.end())
    {
        return fallback;
    }
    try
    {
        const float result = std::stof(it->second);
        return result;
    }
    catch (...)
    {
        return fallback;
    }
}

bool Config::GetBool(std::string_view key, bool fallback) const
{
    const auto it = m_values.find(std::string(key));
    if (it == m_values.end())
    {
        return fallback;
    }
    const std::string lower = ToLower(it->second);
    if (lower == "true" || lower == "1" || lower == "yes" || lower == "on")
    {
        return true;
    }
    if (lower == "false" || lower == "0" || lower == "no" || lower == "off")
    {
        return false;
    }
    return fallback;
}

std::vector<std::string> Config::GetKeys() const
{
    std::vector<std::string> keys;
    keys.reserve(m_values.size());
    for (const auto& [key, value] : m_values)
    {
        keys.push_back(key);
    }
    return keys;
}

} // namespace Aether::Config
