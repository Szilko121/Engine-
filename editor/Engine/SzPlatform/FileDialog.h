#pragma once
#include "SzPlatform/WinInclude.h"
#include "SzCore/FileUtil.h"

namespace sz::dialogs {
// COM must be initialized on the calling thread (CoInitializeEx) - SzEditor/SzSandbox do it in main().
std::optional<fs::path> PickFolder(HWND owner, const wchar_t* title);
std::optional<fs::path> OpenFile(HWND owner, const wchar_t* title, const wchar_t* filterName, const wchar_t* filterSpec);
std::optional<fs::path> SaveFile(HWND owner, const wchar_t* title, const wchar_t* filterName, const wchar_t* filterSpec,
                                 const wchar_t* defaultExt, const std::wstring& defaultName, const fs::path& initialDir);
} // namespace sz::dialogs
