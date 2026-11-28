#pragma once
#include "SzPlatform/WinInclude.h"
#include "SzCore/FileUtil.h"

namespace sz {
class Window {
public:
    Window() = default;
    ~Window();
    Window(const Window&) = delete; Window& operator=(const Window&) = delete;

    bool Create(const std::wstring& title, int width, int height);
    bool PumpMessages();                       // false once WM_QUIT was received
    HWND Handle() const { return m_hwnd; }
    int Width() const { return m_width; }      // client area, pixels
    int Height() const { return m_height; }
    bool IsMinimized() const { return m_minimized; }
    void SetTitle(const std::wstring& title);
    bool CloseRequested() const { return m_closeRequested; }   // set by the X button / Alt+F4; the app decides
    void ClearCloseRequest() { m_closeRequested = false; }
    void Quit();                               // really closes

    // Return true to swallow the message (e.g. ImGui).
    std::function<bool(HWND, UINT, WPARAM, LPARAM)> messageHook;
    // Files dropped from Windows Explorer; point is in client coordinates.
    std::function<void(std::vector<fs::path>, POINT)> onFilesDropped;
private:
    static LRESULT CALLBACK WndProcThunk(HWND, UINT, WPARAM, LPARAM);
    LRESULT WndProc(HWND, UINT, WPARAM, LPARAM);
    HWND m_hwnd = nullptr;
    int m_width = 0, m_height = 0;
    bool m_minimized = false, m_closeRequested = false;
};
} // namespace sz
