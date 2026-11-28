#include "SzCore/FileUtil.h"
#include <fstream>
#include <format>
#include <system_error>

namespace sz {
std::string PathToUtf8(const fs::path& p) { auto u = p.generic_u8string(); return std::string(u.begin(), u.end()); }
fs::path PathFromUtf8(std::string_view s) { return fs::path(std::u8string(s.begin(), s.end())); }

Result<std::string> ReadTextFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return Error{std::format("Cannot open file: {}", PathToUtf8(p))};
    std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (f.bad()) return Error{std::format("Read error: {}", PathToUtf8(p))};
    return s;
}

Result<void> WriteTextFileAtomic(const fs::path& p, std::string_view text) {
    std::error_code ec;
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    fs::path tmp = p; tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return Error{std::format("Cannot write file: {}", PathToUtf8(tmp))};
        f.write(text.data(), (std::streamsize)text.size());
        f.flush();
        if (!f) return Error{std::format("Write error: {}", PathToUtf8(tmp))};
    }
    fs::rename(tmp, p, ec);
    if (ec) { fs::remove(tmp, ec); return Error{std::format("Cannot replace file {}: {}", PathToUtf8(p), ec.message())}; }
    return {};
}

std::string ToLowerAscii(std::string_view s) { std::string r(s); for (auto& c : r) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a'); return r; }
} // namespace sz
