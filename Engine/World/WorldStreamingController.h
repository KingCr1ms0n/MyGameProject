#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "Resource/Streaming/ResourceStreamer.h"
#include "World/CellEvent.h"
#include "World/WorldPartition.h"

namespace Aether::World
{

// Per-cell streaming asset supplied by the game/runtime layer. Prepare runs on
// a worker thread; Commit and Release run on the render thread.
struct CellStreamingAsset
{
    std::string Id;
    std::string DebugName;
    uint64_t SizeBytes = 0;
    Math::Vector3 WorldPosition = Math::Vector3::Zero();
    float PriorityBias = 0.0f;
    bool Pinned = false;
    std::function<std::shared_ptr<void>()> Prepare;
    std::function<bool(const std::shared_ptr<void>&)> Commit;
    std::function<void()> Release;
};

using CellAssetProvider = std::function<std::vector<CellStreamingAsset>(CellId)>;

// OW-009: bridges WorldPartition CellLifecycle events to ResourceStreamer so
// active cells register real streaming resources and deactivated cells evict
// them. Also applies budget-driven degradation and frame throttling.
class WorldStreamingController
{
public:
    WorldStreamingController(WorldPartition& partition,
        Resource::ResourceStreamer& streamer);
    ~WorldStreamingController();

    WorldStreamingController(const WorldStreamingController&) = delete;
    WorldStreamingController& operator=(const WorldStreamingController&) = delete;

    void SetAssetProvider(CellAssetProvider provider);
    void SetAutoPartitionUpdate(bool enabled) noexcept { m_autoPartitionUpdate = enabled; }

    // Drains queued CellLifecycle events and synchronizes registrations.
    std::size_t ProcessPendingEvents();
    void Update(const Math::Vector3& cameraPos,
        const Resource::StreamingConfig& config);

    // Unsubscribes from lifecycle events and unregisters all cell resources.
    void Shutdown();

    const Resource::StreamingStats& GetStats() const noexcept { return m_streamer.GetStats(); }
    uint32_t GetDegradeLevel() const noexcept { return m_degradeLevel; }
    std::size_t GetManagedCellCount() const noexcept { return m_cellResources.size(); }
    std::size_t GetPendingEventCount() const noexcept;

private:
    void OnCellEvent(const CellEvent& event);
    void RegisterCell(CellId cell, uint32_t layers);
    void UnregisterCell(CellId cell);
    static std::string MakeResourceId(CellId cell, const std::string& assetId);

    WorldPartition& m_partition;
    Resource::ResourceStreamer& m_streamer;
    CellAssetProvider m_provider;
    CellLifecycleSubscription m_subscription = kInvalidCellSubscription;
    mutable std::mutex m_eventMutex;
    std::vector<CellEvent> m_pendingEvents;
    std::unordered_map<CellId, std::vector<std::string>> m_cellResources;
    bool m_autoPartitionUpdate = true;
    uint32_t m_degradeLevel = 0;
};

} // namespace Aether::World
