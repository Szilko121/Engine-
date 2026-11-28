#pragma once
#include "SzCore/Types.h"
#include <format>
#include <mutex>
#include <deque>
#include <fstream>
#include <filesystem>

namespace sz {
enum class LogLevel : int { Trace = 0, Info = 1, Warn = 2, Error = 3 };

struct LogEntry {
    u64 id = 0;
    double time = 0;
    LogLevel level = LogLevel::Info;
    std::string category, message, file;
    int line = 0;
};

// Thread-safe logger: ring buffer (for the editor Console), optional file, debug output.
class Logger {
public:
    static Logger& Get();
    void Write(LogLevel level, std::string_view category, std::string message, const char* file = "", int line = 0);
    void SetFile(const std::string& utf8Path);
    void SetMaxEntries(size_t n);
    u64 Revision() const;                       // increments on every entry
    std::vector<LogEntry> Snapshot() const;     // copy of the ring buffer
    size_t Count(LogLevel level) const;         // number of entries of a level in the ring
private:
    Logger();
    mutable std::mutex m_mutex;
    std::deque<LogEntry> m_entries;
    size_t m_max = 5000;
    u64 m_next = 1;
    std::ofstream m_file;
    double m_t0 = 0;
};
} // namespace sz

#define SZ_LOG(level, cat, ...) ::sz::Logger::Get().Write(level, cat, std::format(__VA_ARGS__), __FILE__, __LINE__)
#define SZ_TRACE(cat, ...) SZ_LOG(::sz::LogLevel::Trace, cat, __VA_ARGS__)
#define SZ_INFO(cat, ...)  SZ_LOG(::sz::LogLevel::Info,  cat, __VA_ARGS__)
#define SZ_WARN(cat, ...)  SZ_LOG(::sz::LogLevel::Warn,  cat, __VA_ARGS__)
#define SZ_ERROR(cat, ...) SZ_LOG(::sz::LogLevel::Error, cat, __VA_ARGS__)
