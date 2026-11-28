#include "SzCore/Log.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace sz {
namespace {
double NowSeconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}
const char* LevelName(LogLevel l) {
    switch (l) { case LogLevel::Trace: return "TRACE"; case LogLevel::Info: return "INFO "; case LogLevel::Warn: return "WARN "; default: return "ERROR"; }
}
}

Logger::Logger() { m_t0 = NowSeconds(); }
Logger& Logger::Get() { static Logger inst; return inst; }

void Logger::SetFile(const std::string& utf8Path) {
    std::lock_guard lk(m_mutex);
    if (m_file.is_open()) m_file.close();
    m_file.open(std::filesystem::path(std::u8string(utf8Path.begin(), utf8Path.end())), std::ios::out | std::ios::trunc);
}
void Logger::SetMaxEntries(size_t n) { std::lock_guard lk(m_mutex); m_max = n < 16 ? 16 : n; }

void Logger::Write(LogLevel level, std::string_view category, std::string message, const char* file, int line) {
    LogEntry e;
    e.level = level; e.category = std::string(category); e.message = std::move(message);
    e.file = file ? file : ""; e.line = line; e.time = NowSeconds() - m_t0;
    std::string text = std::format("[{:9.3f}] [{}] [{}] {}\n", e.time, LevelName(level), e.category, e.message);
    {
        std::lock_guard lk(m_mutex);
        e.id = m_next++;
        if (m_file.is_open()) { m_file << text; m_file.flush(); }
        m_entries.push_back(std::move(e));
        while (m_entries.size() > m_max) m_entries.pop_front();
    }
    std::fputs(text.c_str(), level == LogLevel::Error ? stderr : stdout);
#ifdef _WIN32
    OutputDebugStringA(text.c_str());
#endif
}

u64 Logger::Revision() const { std::lock_guard lk(m_mutex); return m_next; }
std::vector<LogEntry> Logger::Snapshot() const { std::lock_guard lk(m_mutex); return {m_entries.begin(), m_entries.end()}; }
size_t Logger::Count(LogLevel level) const {
    std::lock_guard lk(m_mutex); size_t n = 0;
    for (auto& e : m_entries) n += (e.level == level);
    return n;
}

namespace detail {
[[noreturn]] void AssertFailed(const char* expr, const char* msg, const char* file, int line) {
    Logger::Get().Write(LogLevel::Error, "Assert", std::format("{} ({})", msg, expr), file, line);
#ifdef _MSC_VER
    __debugbreak();
#endif
    std::abort();
}
}
} // namespace sz
