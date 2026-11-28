#pragma once
#include "SzCore/Types.h"
#include <filesystem>

namespace sz {
namespace fs = std::filesystem;
// All engine-internal paths are UTF-8 strings; these helpers keep non-ASCII names (e.g. "árvíztűrő") intact on Windows.
std::string PathToUtf8(const fs::path& p);
fs::path PathFromUtf8(std::string_view s);
Result<std::string> ReadTextFile(const fs::path& p);
// Writes to "<file>.tmp" then renames over the target, so a crash never leaves a half-written file.
Result<void> WriteTextFileAtomic(const fs::path& p, std::string_view text);
std::string ToLowerAscii(std::string_view s);
} // namespace sz
