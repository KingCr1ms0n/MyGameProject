#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "Core/Math/Vector3.h"

namespace Aether::Resource
{

// Stage 11 resource streaming: distance-prioritized, budgeted async residency
// management for GPU textures / meshes / LOD tiers.
//
// CPU-side decode or generation runs on a worker thread via std::async;
// GPU commit and release always run on the calling (render) thread.
struct StreamingConfig
{
    bool Enabled = false;
    uint64_t BudgetBytes = 64ull * 1024ull * 1024ull;
    uint32_t MaxLoadsPerFrame = 2;
    uint32_t MaxEvictionsPerFrame = 2;
    float LoadDistance = 60.0f;
    float UnloadDistance = 90.0f;
    uint32_t CooldownFrames = 4;
};

enum class StreamingResourceState : uint8_t
{
    Unloaded = 0,
    Loading,
    Resident
};

struct StreamingStats
{
    uint32_t TotalCount = 0;
    uint32_t ResidentCount = 0;
    uint32_t PendingCount = 0;
    uint64_t ResidentBytes = 0;
    uint64_t BudgetBytes = 0;
    uint32_t LoadsThisFrame = 0;
    uint32_t EvictionsThisFrame = 0;
    double TotalPrepareMilliseconds = 0.0;
};

struct StreamingResourceDesc
{
    std::string Id;
    std::string DebugName;
    uint64_t SizeBytes = 0;
    Math::Vector3 WorldPosition = Math::Vector3::Zero();
    float PriorityBias = 0.0f;
    bool Pinned = false;
    // CPU-only work (decode from disk / procedural generation).
    std::function<std::shared_ptr<void>()> Prepare;
    // Render-thread GPU upload. Returns false on failure.
    std::function<bool(const std::shared_ptr<void>&)> Commit;
    // Render-thread GPU release (e.g. restore fallback resource).
    std::function<void()> Release;
};

class ResourceStreamer
{
public:
    bool Register(const StreamingResourceDesc& desc);
    bool Unregister(const std::string& id);
    // Releases all loaded payloads while keeping registrations intact.
    void ReleaseAll();
    void Clear() noexcept;

    // Advances residency by one frame. When disabled, all streamed resources
    // are released so the scene falls back to its low-detail placeholders.
    void Update(const Math::Vector3& cameraPosition, const StreamingConfig& config);

    StreamingResourceState GetState(const std::string& id) const;
    const StreamingStats& GetStats() const noexcept { return m_stats; }
    bool IsResident(const std::string& id) const
    {
        return GetState(id) == StreamingResourceState::Resident;
    }
    std::vector<std::string> GetResidentIds() const;

private:
    struct PrepareResult
    {
        std::shared_ptr<void> Payload;
        double PrepareMilliseconds = 0.0;
    };

    struct Entry
    {
        StreamingResourceDesc Desc;
        StreamingResourceState State = StreamingResourceState::Unloaded;
        std::shared_ptr<void> Payload;
        std::future<PrepareResult> Pending;
        uint32_t Cooldown = 0;
        float LastPriority = -1.0f;
        float LastDistance = 0.0f;
    };

    float ComputePriority(const Entry& entry, const Math::Vector3& cameraPosition) const;
    void ReleaseEntry(Entry& entry);

    std::unordered_map<std::string, Entry> m_entries;
    StreamingStats m_stats;
};

} // namespace Aether::Resource
