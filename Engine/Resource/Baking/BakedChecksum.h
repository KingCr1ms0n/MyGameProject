#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>

#include "Scene/Serialization/Json.h"

namespace Aether::Resource::Baking
{

// FNV-1a 64-bit checksum shared by baked artifacts, incremental bake keys and
// the GamePackager manifest. Same constants/hex formatting as
// Tools/GamePackager/main.cpp so package manifests stay byte-compatible.
constexpr uint64_t kFnv1aOffsetBasis = 0xcbf29ce484222325ull;
constexpr uint64_t kFnv1aPrime = 0x100000001b3ull;

inline std::string HashToHex(uint64_t hash)
{
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out(16u, '0');
    for (int i = 15; i >= 0; --i)
    {
        out[static_cast<std::size_t>(i)] = kDigits[hash & 0xFu];
        hash >>= 4;
    }
    return out;
}

inline uint64_t ParseHex64(std::string_view hex) noexcept
{
    uint64_t value = 0u;
    for (char c : hex)
    {
        uint64_t digit = 0u;
        if (c >= '0' && c <= '9') digit = static_cast<uint64_t>(c - '0');
        else if (c >= 'a' && c <= 'f') digit = static_cast<uint64_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') digit = static_cast<uint64_t>(c - 'A' + 10);
        else return 0u;
        value = (value << 4) | digit;
    }
    return value;
}

class Fnv1aHasher
{
public:
    Fnv1aHasher() noexcept = default;

    void Update(const void* data, std::size_t size) noexcept
    {
        const auto* bytes = static_cast<const uint8_t*>(data);
        for (std::size_t i = 0; i < size; ++i)
        {
            m_hash ^= static_cast<uint64_t>(bytes[i]);
            m_hash *= kFnv1aPrime;
        }
    }

    void Update(std::span<const uint8_t> bytes) noexcept
    {
        Update(bytes.data(), bytes.size());
    }

    void Update(std::string_view text) noexcept
    {
        Update(text.data(), text.size());
    }

    template <typename T>
    void UpdatePod(const T& value) noexcept
    {
        static_assert(!std::is_pointer_v<T>, "Hash the pointed-to value explicitly");
        Update(&value, sizeof(T));
    }

    uint64_t Value() const noexcept { return m_hash; }
    std::string ToHex() const { return HashToHex(m_hash); }

private:
    uint64_t m_hash = kFnv1aOffsetBasis;
};

inline uint64_t Fnv1a64(const void* data, std::size_t size) noexcept
{
    Fnv1aHasher hasher;
    hasher.Update(data, size);
    return hasher.Value();
}

inline uint64_t Fnv1a64(std::span<const uint8_t> bytes) noexcept
{
    return Fnv1a64(bytes.data(), bytes.size());
}

inline uint64_t Fnv1a64(std::string_view text) noexcept
{
    return Fnv1a64(text.data(), text.size());
}

// Deterministic little-endian primitive mixers used for structured keys.
inline void HashBool(Fnv1aHasher& hasher, bool value) noexcept
{
    const uint8_t byte = value ? 1u : 0u;
    hasher.UpdatePod(byte);
}

inline void HashInt32(Fnv1aHasher& hasher, int32_t value) noexcept
{
    const uint32_t bits = static_cast<uint32_t>(value);
    const std::array<uint8_t, 4> bytes = {
        static_cast<uint8_t>(bits & 0xFFu),
        static_cast<uint8_t>((bits >> 8) & 0xFFu),
        static_cast<uint8_t>((bits >> 16) & 0xFFu),
        static_cast<uint8_t>((bits >> 24) & 0xFFu)
    };
    hasher.Update(bytes.data(), bytes.size());
}

inline void HashUInt32(Fnv1aHasher& hasher, uint32_t value) noexcept
{
    const std::array<uint8_t, 4> bytes = {
        static_cast<uint8_t>(value & 0xFFu),
        static_cast<uint8_t>((value >> 8) & 0xFFu),
        static_cast<uint8_t>((value >> 16) & 0xFFu),
        static_cast<uint8_t>((value >> 24) & 0xFFu)
    };
    hasher.Update(bytes.data(), bytes.size());
}

inline void HashUInt64(Fnv1aHasher& hasher, uint64_t value) noexcept
{
    for (int shift = 0; shift < 64; shift += 8)
    {
        const uint8_t byte = static_cast<uint8_t>((value >> shift) & 0xFFu);
        hasher.UpdatePod(byte);
    }
}

inline void HashFloat(Fnv1aHasher& hasher, float value) noexcept
{
    uint32_t bits = 0u;
    static_assert(sizeof(bits) == sizeof(value));
    std::memcpy(&bits, &value, sizeof(bits));
    HashUInt32(hasher, bits);
}

inline void HashString(Fnv1aHasher& hasher, std::string_view text) noexcept
{
    HashUInt64(hasher, static_cast<uint64_t>(text.size()));
    hasher.Update(text);
}

inline void HashJson(Fnv1aHasher& hasher, const Scene::Serialization::JsonValue& value) noexcept
{
    using Json = Scene::Serialization::JsonValue;
    HashUInt32(hasher, static_cast<uint32_t>(value.GetType()));
    switch (value.GetType())
    {
    case Json::Type::Bool:
        HashBool(hasher, value.AsBool());
        break;
    case Json::Type::Number:
        HashUInt64(hasher, static_cast<uint64_t>(value.AsDouble()));
        break;
    case Json::Type::String:
        HashString(hasher, value.AsString());
        break;
    case Json::Type::Array:
    case Json::Type::Object:
        // Dump uses deterministic std::map key order; avoiding GetObject()
        // also prevents collision with the Win32 GetObject macro.
        HashString(hasher, value.Dump(0));
        break;
    default:
        break;
    }
}

} // namespace Aether::Resource::Baking
