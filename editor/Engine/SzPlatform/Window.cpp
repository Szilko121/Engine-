#include "SzPlatform/Window.h"
#include "SzCore/Log.h"
#include <shellapi.h>

namespace sz {
namespace {
const wchar_t* kClassName = L"SzEngineNextWindow";
}

Window::~Window() { if (m_hwnd) DestroyWindow(m_hwnd); }

bool Window::Create(const std::wstring& title, int w, int h) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc); wc.style = CS_HREDRAW | CS_VREDRAW; wc.lpfnWndProc = WndProcThunk; wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW)); wc.lpszClassName = kClassName;
    wc.hIcon = LoadIconW(nullptr, reinterpret_cast<LPCWSTR>(IDI_APPLICATION));
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) { SZ_ERROR("Platform", "RegisterClassEx failed ({})", GetLastError()); return false; }
    RECT r{0, 0, w, h};
    AdjustWindowRectEx(&r, WS_OVERLAPPEDWINDOW, FALSE, 0);
    m_hwnd = CreateWindowExW(0, kClassName, title.c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, this);
    if (!m_hwnd) { SZ_ERROR("Platform", "CreateWindowEx failed ({})", GetLastError()); return false; }
    DragAcceptFiles(m_hwnd, TRUE);
    ShowWindow(m_hwnd, SW_SHOWMAXIMIZED);
    UpdateWindow(m_hwnd);
    RECT c; GetClientRect(m_hwnd, &c); m_width = c.right - c.left; m_height = c.bottom - c.top;
    return true;
}

bool Window::PumpMessages() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) return false;
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    return true;
}
void Window::SetTitle(const std::wstring& t) { if (m_hwnd) SetWindowTextW(m_hwnd, t.c_str()); }
void Window::Quit() { PostQuitMessage(0); }

LRESULT CALLBACK Window::WndProcThunk(HWND h, UINT m, WPARAM w, LPARAM l) {
    Window* self = nullptr;
    if (m == WM_NCCREATE) { self = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams); SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self)); if (self) self->m_hwnd = h; }
    else self = reinterpret_cast<Window*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    return self ? self->WndProc(h, m, w, l) : DefWindowProcW(h, m, w, l);
}

LRESULT Window::WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (messageHook && messageHook(h, m, w, l)) return 1;
    switch (m) {
    case WM_SIZE:
        m_minimized = (w == SIZE_MINIMIZED);
        if (!m_minimized) { m_width = LOWORD(l); m_height = HIWORD(l); }
        return 0;
    case WM_GETMINMAXINFO: { auto* mmi = reinterpret_cast<MINMAXINFO*>(l); mmi->ptMinTrackSize = {800, 500}; return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_CLOSE: m_closeRequested = true; return 0;           // the application decides (unsaved changes prompt)
    case WM_DESTROY: PostQuitMessage(0); return 0;
    case WM_DROPFILES: {
        HDROP drop = reinterpret_cast<HDROP>(w);
        POINT pt{}; DragQueryPoint(drop, &pt);
        UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        std::vector<fs::path> files;
        for (UINT i = 0; i < n; ++i) {
            UINT len = DragQueryFileW(drop, i, nullptr, 0);
            std::wstring s(len, L'\0'); DragQueryFileW(drop, i, s.data(), len + 1);
            files.emplace_back(s);
        }
        DragFinish(drop);
        if (onFilesDropped && !files.empty()) onFilesDropped(std::move(files), pt);
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}
} // namespace sz
