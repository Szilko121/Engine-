#include "Core/Window.hpp"
#include <stdexcept>
#include <iostream>

namespace MyEngine
{

static void GLFWErrorCallback(int error, const char* description)
{
    std::cerr << "[GLFW Error " << error << "]: " << description << std::endl;
}

Window::Window(const WindowProps& props)
{
    Init(props);
}

Window::~Window()
{
    Shutdown();
}

void Window::Init(const WindowProps& props)
{
    m_Data.Title  = props.Title;
    m_Data.Width  = props.Width;
    m_Data.Height = props.Height;
    m_Data.VSync  = props.VSync;

    if (!glfwInit())
        throw std::runtime_error("Failed to initialize GLFW");

    glfwSetErrorCallback(GLFWErrorCallback);

    // No OpenGL / Vulkan context – we use DX12 or Vulkan surface later
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_RESIZABLE, props.Resizable ? GLFW_TRUE : GLFW_FALSE);

    m_Window = glfwCreateWindow(
        static_cast<int>(m_Data.Width),
        static_cast<int>(m_Data.Height),
        m_Data.Title.c_str(),
        nullptr, nullptr);

    if (!m_Window)
    {
        glfwTerminate();
        throw std::runtime_error("Failed to create GLFW window");
    }

    glfwSetWindowUserPointer(m_Window, &m_Data);

    glfwSetFramebufferSizeCallback(m_Window, [](GLFWwindow* window, int width, int height)
    {
        auto* data = static_cast<WindowData*>(glfwGetWindowUserPointer(window));
        data->Width  = static_cast<uint32_t>(width);
        data->Height = static_cast<uint32_t>(height);
        if (data->EventCallback)
            data->EventCallback();
    });

    std::cout << "[Window] Created " << m_Data.Width << "x" << m_Data.Height
              << " \"" << m_Data.Title << "\"" << std::endl;
}

void Window::Shutdown()
{
    if (m_Window)
    {
        glfwDestroyWindow(m_Window);
        m_Window = nullptr;
    }
    glfwTerminate();
}

void Window::PollEvents()
{
    glfwPollEvents();
}

bool Window::ShouldClose() const
{
    return glfwWindowShouldClose(m_Window) != 0;
}

} // namespace MyEngine
