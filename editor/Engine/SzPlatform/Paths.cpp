#include "SzPlatform/Paths.h"
#include "SzPlatform/WinInclude.h"
#include <shlobj.h>
#include <shellapi.h>

namespace sz {
fs::path GetExecutableDir() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, buf.data(), (DWORD)buf.size());
        if (n < buf.size()) { buf.resize(n); break; }
        buf.resize(buf.size() * 2);
    }
    return fs::path(buf).parent_path();
}
static fs::path Known(const KNOWNFOLDERID& id) {
    PWSTR p = nullptr; fs::path r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) r = p;
    CoTaskMemFree(p);
    return r;
}
fs::path GetUserDataDir() { fs::path p = SZ_EDITOR_DATA_DIR; std::error_code ec; fs::create_directories(p, ec); return p; }
fs::path GetDocumentsDir() { return Known(FOLDERID_Documents); }
void ShowInExplorer(const fs::path& path) {
    std::error_code ec;
    if (fs::is_directory(path, ec)) { ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL); return; }
    std::wstring args = L"/select,\"" + path.wstring() + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}
void OpenWithShell(const fs::path& path) { ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }
} // namespace sz
