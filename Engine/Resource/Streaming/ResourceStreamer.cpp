#include "Resource/Streaming/ResourceStreamer.h"

#include "Core/Threading/TaskGraph.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <tuple>
#include <utility>

namespace Aether::Resource
{

namespace
{

float DistanceTo(const Math::Vector3& a, const Math::Vector3& b)
{
    const float dx = a.X - b.X;
    const float dy = a.Y - b.Y;
    const float dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

} // namespace

bool ResourceStreamer::Register(const StreamingResourceDesc& desc)
{
    if (desc.Id.empty() || !desc.Prepare || !desc.Commit || !desc.Release)
    {
        return false;
    }
    const auto [it, inserted] = m_entries.emplace(desc.Id, Entry{});
    if (!inserted)
    {
        return false;
    }
    it->second.Desc = desc;
    it->second.State = StreamingResourceState::Unloaded;
    m_stats.TotalCount = static_cast<uint32_t>(m_entries.size());
    return true;
}

bool ResourceStreamer::Unregister(const std::string& id)
{
    auto it = m_entries.find(id);
    if (it == m_entries.end())
    {
        return false;
    }
    ReleaseEntry(it->second);
    m_entries.erase(it);
    m_stats.TotalCount = static_cast<uint32_t>(m_entries.size());
    return true;
}

void ResourceStreamer::ReleaseAll()
{
    for (auto& [id, entry] : m_entries)
    {
        ReleaseEntry(entry);
    }
    m_stats = StreamingStats{};
    m_stats.TotalCount = static_cast<uint32_t>(m_entries.size());
}

void ResourceStreamer::Clear() noexcept
{
    for (auto& [id, entry] : m_entries)
    {
        ReleaseEntry(entry);
    }
    m_entries.clear();
    m_stats = StreamingStats{};
}

StreamingResourceState ResourceStreamer::GetState(const std::string& id) const
{
    const auto it = m_entries.find(id);
    return it == m_entries.end() ? StreamingResourceState::Unloaded : it->second.State;
}

std::vector<std::string> ResourceStreamer::GetResidentIds() const
{
    std::vector<std::string> ids;
    for (const auto& [id, entry] : m_entries)
    {
        if (entry.State == StreamingResourceState::Resident)
        {
            ids.push_back(id);
        }
    }
    std::sort(ids.begin(), ids.end());
    return ids;
}

float ResourceStreamer::ComputePriority(
    const Entry& entry, const Math::Vector3& cameraPosition) const
{
    const float distance = DistanceTo(entry.Desc.WorldPosition, cameraPosition);
    const float proximity = 1.0f / (1.0f + distance * 0.25f);
    return entry.Desc.PriorityBias + proximity;
}

void ResourceStreamer::ReleaseEntry(Entry& entry)
{
    if (entry.State == StreamingResourceState::Resident)
    {
        entry.Desc.Release();
    }
    if (entry.Pending.valid())
    {
        // Ensure the worker thread has finished before destroying its state.
        entry.Pending.wait();
        entry.Pending = std::future<PrepareResult>{};
    }
    entry.Payload.reset();
    entry.State = StreamingResourceState::Unloaded;
}

void ResourceStreamer::Update(
    const Math::Vector3& cameraPosition, const StreamingConfig& config)
{
    m_stats = StreamingStats{};
    m_stats.TotalCount = static_cast<uint32_t>(m_entries.size());
    m_stats.BudgetBytes = config.BudgetBytes;

    std::vector<Entry*> all;
    all.reserve(m_entries.size());
    for (auto& [id, entry] : m_entries)
    {
        entry.LastDistance = DistanceTo(entry.Desc.WorldPosition, cameraPosition);
        entry.LastPriority = ComputePriority(entry, cameraPosition);
        if (entry.Cooldown > 0)
        {
            --entry.Cooldown;
        }
        all.push_back(&entry);
    }

    if (!config.Enabled)
    {
        for (Entry* entry : all)
        {
            if (entry->State != StreamingResourceState::Unloaded)
            {
                ReleaseEntry(*entry);
                entry->Cooldown = std::max(entry->Cooldown, config.CooldownFrames);
                ++m_stats.EvictionsThisFrame;
            }
        }
        m_stats.ResidentCount = 0;
        m_stats.PendingCount = 0;
        m_stats.ResidentBytes = 0;
        return;
    }

    // 1. Complete ready async prepares on the render thread.
    uint64_t projectedBytes = 0;
    for (Entry* entry : all)
    {
        if (entry->State == StreamingResourceState::Loading &&
            entry->Pending.valid() &&
            entry->Pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
        {
            PrepareResult result = entry->Pending.get();
            entry->Pending = std::future<PrepareResult>{};
            if (result.Payload && entry->Desc.Commit(result.Payload))
            {
                entry->Payload = result.Payload;
                entry->State = StreamingResourceState::Resident;
            }
            else
            {
                entry->State = StreamingResourceState::Unloaded;
                entry->Cooldown = config.CooldownFrames;
            }
            m_stats.TotalPrepareMilliseconds += result.PrepareMilliseconds;
        }
        if (entry->State == StreamingResourceState::Resident ||
            entry->State == StreamingResourceState::Loading)
        {
            projectedBytes += entry->Desc.SizeBytes;
        }
    }

    // 2. Evict lowest-priority resident entries when above budget.
    //    Resources beyond UnloadDistance are preferred eviction candidates.
    if (projectedBytes > config.BudgetBytes)
    {
        std::vector<Entry*> candidates;
        for (Entry* entry : all)
        {
            if (entry->State == StreamingResourceState::Resident &&
                !entry->Desc.Pinned && entry->Cooldown == 0)
            {
                candidates.push_back(entry);
            }
        }
        std::sort(candidates.begin(), candidates.end(),
            [&config](const Entry* a, const Entry* b)
            {
                return std::make_tuple(
                    a->LastDistance > config.UnloadDistance ? 0 : 1,
                    a->LastPriority, a->Desc.Id) <
                       std::make_tuple(
                    b->LastDistance > config.UnloadDistance ? 0 : 1,
                    b->LastPriority, b->Desc.Id);
            });
        for (Entry* entry : candidates)
        {
            if (projectedBytes <= config.BudgetBytes ||
                m_stats.EvictionsThisFrame >= config.MaxEvictionsPerFrame)
            {
                break;
            }
            ReleaseEntry(*entry);
            projectedBytes -= entry->Desc.SizeBytes;
            entry->Cooldown = config.CooldownFrames;
            ++m_stats.EvictionsThisFrame;
        }
    }

    // 3. Start async prepares for the highest-priority unloaded entries.
    std::vector<Entry*> candidates;
    for (Entry* entry : all)
    {
        if (entry->State == StreamingResourceState::Unloaded &&
            entry->Cooldown == 0 &&
            entry->LastDistance <= config.LoadDistance)
        {
            candidates.push_back(entry);
        }
    }
    std::sort(candidates.begin(), candidates.end(),
        [](const Entry* a, const Entry* b)
        {
            return std::make_tuple(-a->LastPriority, a->Desc.Id) <
                   std::make_tuple(-b->LastPriority, b->Desc.Id);
        });
    for (Entry* entry : candidates)
    {
        if (m_stats.LoadsThisFrame >= config.MaxLoadsPerFrame)
        {
            break;
        }
        // Reserve budget for pending loads as well as resident resources.
        if (projectedBytes + entry->Desc.SizeBytes > config.BudgetBytes &&
            projectedBytes > 0)
        {
            continue;
        }
        const auto prepare = entry->Desc.Prepare;
        auto promise = std::make_shared<std::promise<PrepareResult>>();
        entry->Pending = promise->get_future();
        Threading::GlobalTaskGraph().Submit([prepare, promise]()
        {
            const auto start = std::chrono::steady_clock::now();
            auto payload = prepare();
            const auto end = std::chrono::steady_clock::now();
            promise->set_value(PrepareResult{
                std::move(payload),
                std::chrono::duration<double, std::milli>(end - start).count()
            });
        });
        entry->State = StreamingResourceState::Loading;
        projectedBytes += entry->Desc.SizeBytes;
        ++m_stats.LoadsThisFrame;
    }

    for (const Entry* entry : all)
    {
        if (entry->State == StreamingResourceState::Resident)
        {
            ++m_stats.ResidentCount;
            m_stats.ResidentBytes += entry->Desc.SizeBytes;
        }
        else if (entry->State == StreamingResourceState::Loading)
        {
            ++m_stats.PendingCount;
        }
    }
}

} // namespace Aether::Resource
