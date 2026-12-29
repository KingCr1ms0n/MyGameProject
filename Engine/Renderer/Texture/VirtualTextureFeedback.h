#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "Renderer/Texture/VirtualTexturePageTable.h"

namespace Aether::Renderer
{

// 32-bit software feedback entry written by VirtualTextureSamplePS and
// filtered by FeedbackResolveCS. Layout is mirrored in HLSL:
//   bit  31     : valid flag
//   bits 28..30 : status (0=Request, 1=Locked, 2=Fallback, 3=Invalid)
//   bits 24..27 : virtual mip level
//   bits 12..23 : virtual page Y
//   bits  0..11 : virtual page X
enum class VirtualTextureFeedbackStatus : uint32_t
{
    Request = 0u,
    Locked = 1u,
    Fallback = 2u,
    Invalid = 3u
};

struct VirtualTextureFeedbackResult
{
    std::vector<VirtualPageKey> Requests; // unique, sorted coarsest mip first
    uint64_t RawEntries = 0;
    uint64_t ValidEntries = 0;
    uint64_t UniqueEntries = 0;
    uint64_t InvalidEntries = 0;
    uint64_t DiscardedStatusEntries = 0;
};

// Parses, validates, deduplicates and merges feedback requests. Pure CPU so
// that all encoding/decoding and dedup rules are unit-testable without a GPU.
class VirtualTextureFeedback
{
public:
    static constexpr uint32_t kValidBit = 0x80000000u;
    static constexpr uint32_t kPageXMask = 0xFFFu;
    static constexpr uint32_t kPageYMask = 0xFFFu;
    static constexpr uint32_t kMipMask = 0xFu;
    static constexpr uint32_t kStatusMask = 0x7u;

    static uint32_t Encode(uint32_t pageX, uint32_t pageY, uint32_t mipLevel,
                           VirtualTextureFeedbackStatus status =
                               VirtualTextureFeedbackStatus::Request) noexcept;
    static bool Decode(uint32_t raw, VirtualPageKey& outKey,
                       VirtualTextureFeedbackStatus& outStatus) noexcept;

    bool Initialize(uint32_t mipCount, uint32_t rootPageCount);
    void Shutdown() noexcept;
    bool IsInitialized() const noexcept { return m_mipCount > 0u && m_rootPageCount > 0u; }

    VirtualTextureFeedbackResult Parse(const uint32_t* raw, std::size_t count) const;
    // Merges two already-sorted unique request lists into one sorted unique list.
    static std::vector<VirtualPageKey> MergeUnique(
        const std::vector<VirtualPageKey>& a, const std::vector<VirtualPageKey>& b);
    uint32_t PagesPerRow(uint32_t mipLevel) const noexcept;
    uint32_t GetMipCount() const noexcept { return m_mipCount; }
    uint32_t GetRootPageCount() const noexcept { return m_rootPageCount; }

private:
    uint32_t m_mipCount = 0u;
    uint32_t m_rootPageCount = 0u;
};

} // namespace Aether::Renderer
