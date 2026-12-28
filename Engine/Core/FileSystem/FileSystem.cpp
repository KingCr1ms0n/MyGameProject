#include "Core/FileSystem/FileSystem.h"

#include <algorithm>
#include <fstream>
#include <system_error>

namespace Aether::FileSystem
{

bool Exists(const std::filesystem::path& path)
{
    std::error_code ec;
    return std::filesystem::exists(path, ec);
}

bool IsDirectory(const std::filesystem::path& path)
{
    std::error_code ec;
    return std::filesystem::is_directory(path, ec);
}

bool IsRegularFile(const std::filesystem::path& path)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(path, ec);
}

uintmax_t GetFileSize(const std::filesystem::path& path)
{
    std::error_code ec;
    return std::filesystem::file_size(path, ec);
}

std::filesystem::path Canonicalize(const std::filesystem::path& path)
{
    std::error_code ec;
    const auto resolved = std::filesystem::weakly_canonical(path, ec);
    return ec ? path.lexically_normal() : resolved;
}

bool EnsureDirectory(const std::filesystem::path& directory)
{
    if (directory.empty())
    {
        return false;
    }
    std::error_code ec;
    return std::filesystem::create_directories(directory, ec) || IsDirectory(directory);
}

std::vector<uint8_t> ReadAllBytes(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file)
    {
        return {};
    }
    const auto size = file.tellg();
    if (size < 0)
    {
        return {};
    }
    std::vector<uint8_t> bytes(static_cast<std::size_t>(size));
    file.seekg(0, std::ios::beg);
    if (size > 0)
    {
        file.read(reinterpret_cast<char*>(bytes.data()), size);
        if (!file)
        {
            return {};
        }
    }
    return bytes;
}

bool WriteAllBytes(const std::filesystem::path& path, const std::vector<uint8_t>& bytes)
{
    if (path.has_parent_path() && !EnsureDirectory(path.parent_path()))
    {
        return false;
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file)
    {
        return false;
    }
    if (!bytes.empty())
    {
        file.write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    return static_cast<bool>(file);
}

std::vector<std::filesystem::path> EnumerateFiles(
    const std::filesystem::path& directory, bool recursive)
{
    std::vector<std::filesystem::path> result;
    std::error_code ec;
    if (!IsDirectory(directory))
    {
        return result;
    }
    auto consume = [&](const std::filesystem::directory_entry& entry)
    {
        std::error_code entryEc;
        if (entry.is_regular_file(entryEc))
        {
            result.push_back(entry.path());
        }
    };
    if (recursive)
    {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(directory, ec))
        {
            consume(entry);
        }
    }
    else
    {
        for (const auto& entry : std::filesystem::directory_iterator(directory, ec))
        {
            consume(entry);
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}

std::vector<std::filesystem::path> EnumerateDirectories(
    const std::filesystem::path& directory, bool recursive)
{
    std::vector<std::filesystem::path> result;
    std::error_code ec;
    if (!IsDirectory(directory))
    {
        return result;
    }
    auto consume = [&](const std::filesystem::directory_entry& entry)
    {
        std::error_code entryEc;
        if (entry.is_directory(entryEc))
        {
            result.push_back(entry.path());
        }
    };
    if (recursive)
    {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(directory, ec))
        {
            consume(entry);
        }
    }
    else
    {
        for (const auto& entry : std::filesystem::directory_iterator(directory, ec))
        {
            consume(entry);
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}

void FileSystem::CollectFiles(
    const std::filesystem::path& directory,
    bool recursive,
    std::unordered_map<std::string, std::filesystem::file_time_type>& out)
{
    std::error_code ec;
    if (!IsDirectory(directory))
    {
        return;
    }
    auto consume = [&](const std::filesystem::directory_entry& entry)
    {
        std::error_code entryEc;
        if (!entry.is_regular_file(entryEc))
        {
            return;
        }
        const auto key = entry.path().generic_string();
        const auto stamp = entry.last_write_time(entryEc);
        if (!entryEc)
        {
            out[key] = stamp;
        }
    };
    if (recursive)
    {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(directory, ec))
        {
            consume(entry);
        }
    }
    else
    {
        for (const auto& entry : std::filesystem::directory_iterator(directory, ec))
        {
            consume(entry);
        }
    }
}

WatchId FileSystem::WatchDirectory(
    const std::filesystem::path& directory, FileChangeCallback callback, bool recursive)
{
    if (!callback || !IsDirectory(directory))
    {
        return kInvalidWatch;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    const WatchId id = ++m_nextWatch;
    Watch watch;
    watch.Id = id;
    watch.Directory = Canonicalize(directory);
    watch.Callback = std::move(callback);
    watch.Recursive = recursive;
    CollectFiles(watch.Directory, recursive, watch.Snapshot);
    m_watches.emplace(id, std::move(watch));
    return id;
}

bool FileSystem::Unwatch(WatchId id)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_watches.erase(id) > 0;
}

std::size_t FileSystem::PollWatches()
{
    std::vector<std::pair<FileChangeCallback, FileChangeEvent>> deliveries;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (auto& [id, watch] : m_watches)
        {
            std::unordered_map<std::string, std::filesystem::file_time_type> current;
            CollectFiles(watch.Directory, watch.Recursive, current);

            for (const auto& [key, stamp] : current)
            {
                const auto prev = watch.Snapshot.find(key);
                if (prev == watch.Snapshot.end())
                {
                    deliveries.push_back({watch.Callback, {std::filesystem::path(key), FileEventType::Created}});
                }
                else if (prev->second != stamp)
                {
                    deliveries.push_back({watch.Callback, {std::filesystem::path(key), FileEventType::Modified}});
                }
            }
            for (const auto& [key, stamp] : watch.Snapshot)
            {
                if (current.find(key) == current.end())
                {
                    deliveries.push_back({watch.Callback, {std::filesystem::path(key), FileEventType::Deleted}});
                }
            }
            watch.Snapshot = std::move(current);
        }
    }
    for (const auto& [callback, event] : deliveries)
    {
        if (callback)
        {
            callback(event);
        }
    }
    return deliveries.size();
}

void FileSystem::ClearWatches()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_watches.clear();
}

std::size_t FileSystem::GetWatchCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_watches.size();
}

} // namespace Aether::FileSystem
