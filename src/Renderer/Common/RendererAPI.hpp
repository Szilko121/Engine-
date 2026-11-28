#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace MyEngine
{

enum class RendererBackend
{
    None = 0,
    Vulkan,
    DirectX12
};

class Window; // forward

// Abstract interface for graphics backends
class RendererAPI
{
public:
    virtual ~RendererAPI() = default;

    virtual bool Init(Window& window) = 0;
    virtual void Shutdown() = 0;

    virtual void BeginFrame() = 0;
    virtual void EndFrame() = 0;
    virtual void OnResize(uint32_t width, uint32_t height) = 0;

    virtual RendererBackend GetBackend() const = 0;
    virtual const char* GetBackendName() const = 0;

    // Factory
    static std::unique_ptr<RendererAPI> Create(RendererBackend backend);
};

} // namespace MyEngine
