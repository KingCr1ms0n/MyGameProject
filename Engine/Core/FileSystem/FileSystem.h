#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace Aether::FileSystem
{

enum class FileEventType : uint8_t
{
    Created = 0,
    Modified,
    Deleted
};

struct FileChangeEvent
{
    std::filesystem::path Path;
    FileEventType Type = FileEventType::Modified;
};

using FileChangeCallback = std::function<void(const FileChangeEvent&)>;
using WatchId = uint32_t;
constexpr WatchId kInvalidWatch = 0;

bool Exists(const std::filesystem::path& path);
bool IsDirectory(const std::filesystem::path& path);
bool IsRegularFile(const std::filesystem::path& path);
uintmax_t GetFileSize(const std::filesystem::path& path);
std::filesystem::path Canonicalize(const std::filesystem::path& path);
bool EnsureDirectory(const std::filesystem::path& directory);
std::vector<uint8_t> ReadAllBytes(const std::filesystem::path& path);
bool WriteAllBytes(const std::filesystem::path& path, const std::vector<uint8_t>& bytes);
std::vector<std::filesystem::path> EnumerateFiles(
    const std::filesystem::path& directory, bool recursive = false);
std::vector<std::filesystem::path> EnumerateDirectories(
    const std::filesystem::path& directory, bool recursive = false);

// Portable polling directory watcher suitable for resource hot reload.
// Polling avoids OS-specific handles and is deterministic in unit tests.
class FileSystem
{
public:
    WatchId WatchDirectory(
        const std::filesystem::path& directory,
        FileChangeCallback callback,
        bool recursive = false);
    bool Unwatch(WatchId id);

    // Scans registered directories and invokes callbacks for changes.
    // Returns the number of events delivered.
    std::size_t PollWatches();
    void ClearWatches();
    std::size_t GetWatchCount() const;

private:
    struct Watch
    {
        WatchId Id = kInvalidWatch;
        std::filesystem::path Directory;
        FileChangeCallback Callback;
        bool Recursive = false;
        std::unordered_map<std::string, std::filesystem::file_time_type> Snapshot;
    };

    static void CollectFiles(
        const std::filesystem::path& directory,
        bool recursive,
        std::unordered_map<std::string, std::filesystem::file_time_type>& out);

    mutable std::mutex m_mutex;
    std::unordered_map<WatchId, Watch> m_watches;
    WatchId m_nextWatch = 0;
};

} // namespace Aether::FileSystem
