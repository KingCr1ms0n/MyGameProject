#include "Core/Logging/Log.h"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <iostream>

namespace Aether
{

std::mutex& Log::Mutex()
{
    static std::mutex mutex;
    return mutex;
}

LogLevel& Log::CurrentLevel()
{
    static LogLevel level = LogLevel::Trace;
    return level;
}

std::vector<Log::Sink>& Log::Sinks()
{
    static std::vector<Sink> sinks;
    return sinks;
}

void Log::AddSink(Sink sink)
{
    if (!sink) return;
    std::lock_guard<std::mutex> lock(Mutex());
    Sinks().push_back(std::move(sink));
}

void Log::ClearSinks()
{
    std::lock_guard<std::mutex> lock(Mutex());
    Sinks().clear();
}

void Log::SetLevel(LogLevel level)
{
    std::lock_guard<std::mutex> lock(Mutex());
    CurrentLevel() = level;
}

LogLevel Log::GetLevel()
{
    std::lock_guard<std::mutex> lock(Mutex());
    return CurrentLevel();
}

void Log::Write(LogLevel level, std::string_view category, std::string_view message)
{
    std::lock_guard<std::mutex> lock(Mutex());

    if (level < CurrentLevel())
    {
        return;
    }

    const auto now = std::chrono::system_clock::now();
    const std::time_t time = std::chrono::system_clock::to_time_t(now);
    const auto milliseconds =
        std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;

    std::tm localTime{};
    localtime_s(&localTime, &time);

    char timestamp[32]{};
    std::snprintf(
        timestamp,
        sizeof(timestamp),
        "%02d:%02d:%02d.%03d",
        localTime.tm_hour,
        localTime.tm_min,
        localTime.tm_sec,
        static_cast<int>(milliseconds.count()));

    const char* levelName = "TRACE";
    switch (level)
    {
    case LogLevel::Trace: levelName = "TRACE"; break;
    case LogLevel::Info: levelName = "INFO"; break;
    case LogLevel::Warning: levelName = "WARN"; break;
    case LogLevel::Error: levelName = "ERROR"; break;
    case LogLevel::Fatal: levelName = "FATAL"; break;
    }

    std::ostream& out = (level >= LogLevel::Warning) ? std::cerr : std::cout;
    out << '[' << timestamp << "] [" << levelName << "] [" << category << "] "
        << message << '\n';
    out.flush();

    for (const auto& sink : Sinks())
    {
        sink(level, category, message);
    }
}

} // namespace Aether
