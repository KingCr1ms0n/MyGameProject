#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace Aether::Config
{

// Lightweight sectioned key=value configuration with typed accessors.
// Core-level so Runtime/GameConfig, Resource and Editor can share one format
// without introducing a dependency on the Scene JSON serializer.
class Config
{
public:
    bool LoadFromFile(const std::filesystem::path& path);
    bool SaveToFile(const std::filesystem::path& path) const;
    void LoadFromText(std::string_view text);
    std::string ToText() const;

    void Set(std::string key, std::string value);
    bool Has(std::string_view key) const;
    bool Remove(std::string_view key);
    void Merge(const Config& other);
    void Clear() noexcept;

    std::string GetString(std::string_view key, std::string fallback = {}) const;
    int64_t GetInt(std::string_view key, int64_t fallback = 0) const;
    float GetFloat(std::string_view key, float fallback = 0.0f) const;
    bool GetBool(std::string_view key, bool fallback = false) const;

    std::vector<std::string> GetKeys() const;
    std::size_t GetCount() const noexcept { return m_values.size(); }

private:
    std::map<std::string, std::string> m_values;
};

} // namespace Aether::Config
