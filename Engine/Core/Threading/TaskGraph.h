#pragma once

#include "Core/Threading/FrameSyncPoint.h"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace Aether::Threading
{

using TaskId = uint32_t;
constexpr TaskId kInvalidTaskId = 0;

enum class TaskState : uint8_t
{
    Pending = 0,
    Running,
    Completed,
    Cancelled
};

// Optional cooperative cancellation flag shared across a group of tasks.
class CancelToken
{
public:
    CancelToken() = default;
    explicit CancelToken(std::shared_ptr<std::atomic_bool> flag)
        : m_flag(std::move(flag)) {}

    bool IsCancelled() const noexcept
    {
        return m_flag && m_flag->load(std::memory_order_acquire);
    }

    void Cancel() const
    {
        if (m_flag)
        {
            m_flag->store(true, std::memory_order_release);
        }
    }

private:
    std::shared_ptr<std::atomic_bool> m_flag;
};

// Fixed-size worker pool with explicit task dependencies, cooperative
// cancellation and a frame synchronization point. Work must never call Wait()
// or WaitAll() from inside a worker thread (that would deadlock the pool).
class TaskGraph final : public FrameSyncPoint
{
public:
    // workerCount == 0 selects hardware_concurrency() (minimum 2).
    explicit TaskGraph(std::size_t workerCount = 0);
    ~TaskGraph() override;

    TaskGraph(const TaskGraph&) = delete;
    TaskGraph& operator=(const TaskGraph&) = delete;

    TaskId Submit(
        std::function<void()> work,
        std::vector<TaskId> dependencies = {},
        CancelToken token = {});

    // Cancels a pending task and cascades cancellation to its dependents.
    // A running task can only be flagged cooperatively through its token.
    bool Cancel(TaskId id);
    void CancelAll();

    TaskState GetState(TaskId id) const;
    bool IsDone(TaskId id) const;
    void Wait(TaskId id);
    void WaitAll();

    // FrameSyncPoint implementation.
    void BeginFrame(uint64_t frameNumber) override;
    void WaitForFrameTasks() override;
    uint64_t GetFrameNumber() const noexcept override
    {
        return m_frameNumber.load(std::memory_order_acquire);
    }

    std::size_t GetWorkerCount() const noexcept { return m_workers.size(); }
    std::size_t GetPendingTaskCount() const;
    std::size_t GetActiveTaskCount() const;
    uint64_t GetCompletedTaskCount() const;
    void PruneCompleted();

private:
    struct Task
    {
        TaskId Id = kInvalidTaskId;
        std::function<void()> Work;
        std::vector<TaskId> Dependencies;
        std::vector<TaskId> Dependents;
        std::size_t RemainingDependencies = 0;
        TaskState State = TaskState::Pending;
        CancelToken Token;
        uint64_t Frame = 0;
    };

    void WorkerLoop();
    void FinishTaskLocked(TaskId id, TaskState result);
    void CancelPendingLocked(TaskId id);
    void PruneCompletedLocked();
    static bool IsTerminal(TaskState state) noexcept;

    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::unordered_map<TaskId, Task> m_tasks;
    std::deque<TaskId> m_ready;
    std::vector<std::thread> m_workers;
    TaskId m_nextId = 0;
    std::atomic<uint64_t> m_frameNumber{0};
    std::size_t m_activeCount = 0;
    uint64_t m_completedCount = 0;
    bool m_stopping = false;
};

// Process-wide instance used by AssetManager::LoadAsync and
// ResourceStreamer::Prepare. Isolated TaskGraph instances can still be
// constructed by tests and by subsystems that need their own worker budget.
TaskGraph& GlobalTaskGraph();

} // namespace Aether::Threading
