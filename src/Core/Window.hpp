#pragma once

#include <string>
#include <functional>
#include <cstdint>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#ifdef _WIN32
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

namespace MyEngine
{

struct WindowProps
{
    std::string Title = "SzEngine Next";
    uint32_t    Width  = 1600;
    uint32_t    Height = 900;
    bool        Resizable = true;
    bool        VSync = true;
};

class Window
{
public:
    using EventCallbackFn = std::function<void()>;

    explicit Window(const WindowProps& props = WindowProps{});
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    void PollEvents();
    bool ShouldClose() const;

    GLFWwindow* GetNativeHandle() const { return m_Window; }
    uint32_t GetWidth()  const { return m_Data.Width; }
    uint32_t GetHeight() const { return m_Data.Height; }

#ifdef _WIN32
    HWND GetWin32Handle() const { return glfwGetWin32Window(m_Window); }
#endif

    void SetEventCallback(const EventCallbackFn& callback) { m_Data.EventCallback = callback; }

private:
    void Init(const WindowProps& props);
    void Shutdown();

    struct WindowData
    {
        std::string Title;
        uint32_t Width  = 0;
        uint32_t Height = 0;
        bool VSync = true;
        EventCallbackFn EventCallback;
    };

    GLFWwindow* m_Window = nullptr;
    WindowData  m_Data;
};

} // namespace MyEngine
