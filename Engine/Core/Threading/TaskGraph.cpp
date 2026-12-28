#include "Core/Threading/TaskGraph.h"

#include <algorithm>
#include <utility>

namespace Aether::Threading
{

namespace
{

bool IsTerminalState(TaskState state) noexcept
{
    return state == TaskState::Completed || state == TaskState::Cancelled;
}

} // namespace

TaskGraph::TaskGraph(std::size_t workerCount)
{
    if (workerCount == 0)
    {
        const unsigned int hardware = std::thread::hardware_concurrency();
        workerCount = hardware < 2 ? 2 : static_cast<std::size_t>(hardware);
    }
    m_workers.reserve(workerCount);
    for (std::size_t i = 0; i < workerCount; ++i)
    {
        m_workers.emplace_back([this]() { WorkerLoop(); });
    }
}

TaskGraph::~TaskGraph()
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stopping = true;
    }
    m_cv.notify_all();
    for (auto& worker : m_workers)
    {
        if (worker.joinable())
        {
            worker.join();
        }
    }
}

bool TaskGraph::IsTerminal(TaskState state) noexcept
{
    return IsTerminalState(state);
}

TaskId TaskGraph::Submit(
    std::function<void()> work,
    std::vector<TaskId> dependencies,
    CancelToken token)
{
    if (!work)
    {
        return kInvalidTaskId;
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    const TaskId id = ++m_nextId;
    Task task;
    task.Id = id;
    task.Work = std::move(work);
    task.Dependencies = std::move(dependencies);
    task.Token = std::move(token);
    task.Frame = m_frameNumber;

    bool cancelled = task.Token.IsCancelled();
    for (TaskId depId : task.Dependencies)
    {
        const auto it = m_tasks.find(depId);
        if (it == m_tasks.end() || IsTerminalState(it->second.State))
        {
            continue;
        }
        if (it->second.State == TaskState::Cancelled)
        {
            cancelled = true;
            continue;
        }
        ++task.RemainingDependencies;
        it->second.Dependents.push_back(id);
    }

    task.State = cancelled ? TaskState::Cancelled : TaskState::Pending;
    if (cancelled)
    {
        // Cascading cancellation is handled by FinishTaskLocked only if the
        // task is registered first; insert then propagate.
        m_tasks.emplace(id, std::move(task));
        FinishTaskLocked(id, TaskState::Cancelled);
        m_cv.notify_all();
        return id;
    }

    const bool ready = task.RemainingDependencies == 0;
    m_tasks.emplace(id, std::move(task));
    ++m_activeCount;
    if (ready)
    {
        m_ready.push_back(id);
        m_cv.notify_one();
    }
    return id;
}

void TaskGraph::WorkerLoop()
{
    for (;;)
    {
        TaskId id = kInvalidTaskId;
        std::function<void()> work;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_cv.wait(lock, [this]() { return m_stopping || !m_ready.empty(); });
            if (m_stopping && m_ready.empty())
            {
                return;
            }
            id = m_ready.front();
            m_ready.pop_front();

            auto it = m_tasks.find(id);
            if (it == m_tasks.end() || it->second.State != TaskState::Pending)
            {
                continue;
            }
            if (it->second.Token.IsCancelled())
            {
                FinishTaskLocked(id, TaskState::Cancelled);
                m_cv.notify_all();
                continue;
            }
            it->second.State = TaskState::Running;
            work = it->second.Work;
        }

        if (work)
        {
            work();
        }

        TaskState result = TaskState::Completed;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            auto it = m_tasks.find(id);
            if (it != m_tasks.end() && it->second.Token.IsCancelled() &&
                it->second.State != TaskState::Completed)
            {
                result = TaskState::Cancelled;
            }
            FinishTaskLocked(id, result);
        }
        m_cv.notify_all();
    }
}

void TaskGraph::FinishTaskLocked(TaskId id, TaskState result)
{
    auto it = m_tasks.find(id);
    if (it == m_tasks.end() || IsTerminalState(it->second.State))
    {
        return;
    }

    const bool wasActive = it->second.State == TaskState::Pending ||
                           it->second.State == TaskState::Running;
    it->second.State = result;
    if (wasActive)
    {
        --m_activeCount;
    }
    if (result == TaskState::Completed)
    {
        ++m_completedCount;
    }
    it->second.Work = nullptr;

    const std::vector<TaskId> dependents = it->second.Dependents;
    for (TaskId dependentId : dependents)
    {
        auto depIt = m_tasks.find(dependentId);
        if (depIt == m_tasks.end() || IsTerminalState(depIt->second.State))
        {
            continue;
        }
        if (result == TaskState::Cancelled)
        {
            CancelPendingLocked(dependentId);
        }
        else
        {
            if (depIt->second.RemainingDependencies > 0)
            {
                --depIt->second.RemainingDependencies;
            }
            if (depIt->second.RemainingDependencies == 0 &&
                depIt->second.State == TaskState::Pending &&
                !depIt->second.Token.IsCancelled())
            {
                m_ready.push_back(dependentId);
            }
        }
    }
}

void TaskGraph::CancelPendingLocked(TaskId id)
{
    auto it = m_tasks.find(id);
    if (it == m_tasks.end() || it->second.State != TaskState::Pending)
    {
        return;
    }
    FinishTaskLocked(id, TaskState::Cancelled);
}

bool TaskGraph::Cancel(TaskId id)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_tasks.find(id);
    if (it == m_tasks.end() || IsTerminalState(it->second.State))
    {
        return false;
    }
    it->second.Token.Cancel();
    if (it->second.State == TaskState::Pending)
    {
        FinishTaskLocked(id, TaskState::Cancelled);
        m_cv.notify_all();
    }
    return true;
}

void TaskGraph::CancelAll()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto& [id, task] : m_tasks)
    {
        task.Token.Cancel();
    }
    std::vector<TaskId> pending;
    for (const auto& [id, task] : m_tasks)
    {
        if (task.State == TaskState::Pending)
        {
            pending.push_back(id);
        }
    }
    for (TaskId id : pending)
    {
        FinishTaskLocked(id, TaskState::Cancelled);
    }
    m_ready.clear();
    m_cv.notify_all();
}

TaskState TaskGraph::GetState(TaskId id) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_tasks.find(id);
    return it == m_tasks.end() ? TaskState::Completed : it->second.State;
}

bool TaskGraph::IsDone(TaskId id) const
{
    return IsTerminal(GetState(id));
}

void TaskGraph::Wait(TaskId id)
{
    if (id == kInvalidTaskId)
    {
        return;
    }
    std::unique_lock<std::mutex> lock(m_mutex);
    m_cv.wait(lock, [this, id]()
    {
        const auto it = m_tasks.find(id);
        return it == m_tasks.end() || IsTerminalState(it->second.State);
    });
}

void TaskGraph::WaitAll()
{
    std::unique_lock<std::mutex> lock(m_mutex);
    m_cv.wait(lock, [this]() { return m_activeCount == 0; });
}

void TaskGraph::BeginFrame(uint64_t frameNumber)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_frameNumber = frameNumber;
    PruneCompletedLocked();
}

void TaskGraph::WaitForFrameTasks()
{
    WaitAll();
    std::lock_guard<std::mutex> lock(m_mutex);
    PruneCompletedLocked();
}

void TaskGraph::PruneCompleted()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    PruneCompletedLocked();
}

void TaskGraph::PruneCompletedLocked()
{
    for (auto it = m_tasks.begin(); it != m_tasks.end();)
    {
        if (IsTerminalState(it->second.State))
        {
            it = m_tasks.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

std::size_t TaskGraph::GetPendingTaskCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::size_t count = 0;
    for (const auto& [id, task] : m_tasks)
    {
        if (task.State == TaskState::Pending)
        {
            ++count;
        }
    }
    return count;
}

std::size_t TaskGraph::GetActiveTaskCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_activeCount;
}

uint64_t TaskGraph::GetCompletedTaskCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_completedCount;
}

TaskGraph& GlobalTaskGraph()
{
    static TaskGraph graph;
    return graph;
}

} // namespace Aether::Threading
