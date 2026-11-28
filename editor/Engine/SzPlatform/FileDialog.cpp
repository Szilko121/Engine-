#include "SzPlatform/FileDialog.h"
#include <shobjidl.h>
#include <shlobj.h>
#include <wrl/client.h>

namespace sz::dialogs {
using Microsoft::WRL::ComPtr;
namespace {
std::optional<fs::path> Run(IFileDialog* d, HWND owner) {
    if (FAILED(d->Show(owner))) return std::nullopt;       // cancelled
    ComPtr<IShellItem> item;
    if (FAILED(d->GetResult(&item))) return std::nullopt;
    PWSTR p = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) return std::nullopt;
    fs::path r(p); CoTaskMemFree(p);
    return r;
}
void SetFilter(IFileDialog* d, const wchar_t* name, const wchar_t* spec) {
    COMDLG_FILTERSPEC f{name, spec};
    d->SetFileTypes(1, &f); d->SetFileTypeIndex(1);
}
}

std::optional<fs::path> PickFolder(HWND owner, const wchar_t* title) {
    ComPtr<IFileOpenDialog> d;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&d)))) return std::nullopt;
    DWORD opts = 0; d->GetOptions(&opts); d->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    d->SetTitle(title);
    return Run(d.Get(), owner);
}
std::optional<fs::path> OpenFile(HWND owner, const wchar_t* title, const wchar_t* fn, const wchar_t* fs_) {
    ComPtr<IFileOpenDialog> d;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&d)))) return std::nullopt;
    DWORD opts = 0; d->GetOptions(&opts); d->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
    d->SetTitle(title); SetFilter(d.Get(), fn, fs_);
    return Run(d.Get(), owner);
}
std::optional<fs::path> SaveFile(HWND owner, const wchar_t* title, const wchar_t* fn, const wchar_t* fs_, const wchar_t* ext, const std::wstring& defName, const fs::path& dir) {
    ComPtr<IFileSaveDialog> d;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&d)))) return std::nullopt;
    DWORD opts = 0; d->GetOptions(&opts); d->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT);
    d->SetTitle(title); SetFilter(d.Get(), fn, fs_); d->SetDefaultExtension(ext); d->SetFileName(defName.c_str());
    ComPtr<IShellItem> folder;
    if (!dir.empty() && SUCCEEDED(SHCreateItemFromParsingName(dir.c_str(), nullptr, IID_PPV_ARGS(&folder)))) d->SetFolder(folder.Get());
    return Run(d.Get(), owner);
}
} // namespace sz::dialogs
