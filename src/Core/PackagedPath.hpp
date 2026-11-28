#pragma once
#include <windows.h>
#include <filesystem>

namespace MyEngine {
inline std::filesystem::path PackagedRoot;
inline std::filesystem::path PackagedPath(const wchar_t* relative, const wchar_t* fallback) {
    if (!PackagedRoot.empty()) return PackagedRoot / relative;
    wchar_t executable[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, executable, MAX_PATH);
    if (length && length < MAX_PATH) {
        const auto root = std::filesystem::path(executable).parent_path();
        std::error_code error;
        if (std::filesystem::is_regular_file(root / "SzData/Content.szpak", error)) return root / relative;
    }
    return fallback;
}
}
