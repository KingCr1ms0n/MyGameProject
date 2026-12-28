#include "World/WorldStreamingController.h"

#include <algorithm>
#include <utility>

namespace Aether::World
{

WorldStreamingController::WorldStreamingController(
    WorldPartition& partition, Resource::ResourceStreamer& streamer)
    : m_partition(partition), m_streamer(streamer)
{
    m_subscription = m_partition.GetLifecycle().Subscribe(
        [this](const CellEvent& event) { OnCellEvent(event); });
}

WorldStreamingController::~WorldStreamingController()
{
    Shutdown();
}

void WorldStreamingController::Shutdown()
{
    if (m_subscription != kInvalidCellSubscription)
    {
        m_partition.GetLifecycle().Unsubscribe(m_subscription);
        m_subscription = kInvalidCellSubscription;
    }
    ProcessPendingEvents();
    std::vector<CellId> cells;
    cells.reserve(m_cellResources.size());
    for (const auto& [id, resources] : m_cellResources)
    {
        (void)resources;
        cells.push_back(id);
    }
    for (CellId id : cells)
    {
        UnregisterCell(id);
    }
    m_provider = nullptr;
}

void WorldStreamingController::SetAssetProvider(CellAssetProvider provider)
{
    m_provider = std::move(provider);
}

std::size_t WorldStreamingController::GetPendingEventCount() const noexcept
{
    std::lock_guard<std::mutex> lock(m_eventMutex);
    return m_pendingEvents.size();
}

void WorldStreamingController::OnCellEvent(const CellEvent& event)
{
    if (event.Type != CellEventType::Activated &&
        event.Type != CellEventType::Deactivated &&
        event.Type != CellEventType::LayerChanged)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(m_eventMutex);
    m_pendingEvents.push_back(event);
}

std::string WorldStreamingController::MakeResourceId(
    CellId cell, const std::string& assetId)
{
    return "Cell:" + std::to_string(cell.Value()) + ":" + assetId;
}

std::size_t WorldStreamingController::ProcessPendingEvents()
{
    std::vector<CellEvent> events;
    {
        std::lock_guard<std::mutex> lock(m_eventMutex);
        events = std::exchange(m_pendingEvents, {});
    }
    for (const CellEvent& event : events)
    {
        if (event.Type == CellEventType::Deactivated)
        {
            UnregisterCell(event.Id);
        }
        else if (event.Type == CellEventType::Activated ||
                 event.Type == CellEventType::LayerChanged)
        {
            // LayerChanged may add or remove assets; rebuild the cell's set.
            UnregisterCell(event.Id);
            RegisterCell(event.Id, event.Layers);
        }
    }
    return events.size();
}

void WorldStreamingController::RegisterCell(CellId cell, uint32_t layers)
{
    (void)layers;
    if (!m_provider)
    {
        return;
    }
    std::vector<std::string> ids;
    const std::vector<CellStreamingAsset> assets = m_provider(cell);
    ids.reserve(assets.size());
    for (const CellStreamingAsset& asset : assets)
    {
        Resource::StreamingResourceDesc desc;
        desc.Id = MakeResourceId(cell, asset.Id);
        desc.DebugName = asset.DebugName.empty() ? asset.Id : asset.DebugName;
        desc.SizeBytes = asset.SizeBytes;
        desc.WorldPosition = asset.WorldPosition;
        desc.PriorityBias = asset.PriorityBias;
        desc.Pinned = asset.Pinned;
        desc.Prepare = asset.Prepare;
        desc.Commit = asset.Commit;
        desc.Release = asset.Release;
        if (m_streamer.Register(desc))
        {
            ids.push_back(desc.Id);
        }
    }
    m_cellResources[cell] = std::move(ids);
}

void WorldStreamingController::UnregisterCell(CellId cell)
{
    auto it = m_cellResources.find(cell);
    if (it == m_cellResources.end())
    {
        return;
    }
    for (const std::string& id : it->second)
    {
        m_streamer.Unregister(id);
    }
    m_cellResources.erase(it);
}

void WorldStreamingController::Update(
    const Math::Vector3& cameraPos, const Resource::StreamingConfig& config)
{
    if (m_autoPartitionUpdate && config.Enabled)
    {
        m_partition.Update(cameraPos, config.LoadDistance, config.UnloadDistance);
    }
    ProcessPendingEvents();

    Resource::StreamingConfig effective = config;
    const auto& stats = m_streamer.GetStats();
    if (config.Enabled && config.BudgetBytes > 0 &&
        stats.ResidentBytes >= (config.BudgetBytes * 9ull) / 10ull)
    {
        m_degradeLevel = std::min(2u, m_degradeLevel + 1u);
    }
    else if (stats.ResidentBytes <= (config.BudgetBytes * 7ull) / 10ull)
    {
        m_degradeLevel = 0;
    }
    if (m_degradeLevel >= 1u)
    {
        effective.MaxLoadsPerFrame = std::max(1u, config.MaxLoadsPerFrame / 2u);
    }
    if (m_degradeLevel >= 2u)
    {
        effective.LoadDistance = config.LoadDistance * 0.75f;
    }

    m_streamer.Update(cameraPos, effective);
}

} // namespace Aether::World
