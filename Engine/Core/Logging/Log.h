#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Aether::Detail
{

template <typename... Args>
std::string FormatLogMessage(Args&&... args)
{
    std::ostringstream stream;
    (stream << ... << std::forward<Args>(args));
    return stream.str();
}

} // namespace Aether::Detail

namespace Aether
{

enum class LogLevel : uint8_t
{
    Trace = 0,
    Info,
    Warning,
    Error,
    Fatal
};

class Log
{
public:
    using Sink = std::function<void(LogLevel, std::string_view, std::string_view)>;

    static void SetLevel(LogLevel level);
    static LogLevel GetLevel();
    static void Write(LogLevel level, std::string_view category, std::string_view message);

    // Optional sinks receive log messages under the log mutex (Editor Console).
    // Sinks must not call Log::Write recursively.
    static void AddSink(Sink sink);
    static void ClearSinks();

private:
    static std::mutex& Mutex();
    static LogLevel& CurrentLevel();
    static std::vector<Sink>& Sinks();
};

} // namespace Aether

#define AETHER_LOG(level, category, ...) \
    ::Aether::Log::Write( \
        ::Aether::LogLevel::level, \
        category, \
        ::Aether::Detail::FormatLogMessage(__VA_ARGS__))

#define AETHER_LOG_TRACE(category, ...) AETHER_LOG(Trace, category, __VA_ARGS__)
#define AETHER_LOG_INFO(category, ...) AETHER_LOG(Info, category, __VA_ARGS__)
#define AETHER_LOG_WARNING(category, ...) AETHER_LOG(Warning, category, __VA_ARGS__)
#define AETHER_LOG_ERROR(category, ...) AETHER_LOG(Error, category, __VA_ARGS__)
#define AETHER_LOG_FATAL(category, ...) AETHER_LOG(Fatal, category, __VA_ARGS__)
