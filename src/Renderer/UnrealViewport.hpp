#pragma once

#include <windows.h>
#include <filesystem>
#include <vector>
#include "SceneBridge.h"

namespace MyEngine {
class Camera;
class Scene;
enum class UnrealDemo { ThirdPerson, TimeOfDay, Basic };
void LaunchUnrealDemo(UnrealDemo demo);

class UnrealViewport {
public:
    ~UnrealViewport();
    void Open(HWND parent, const std::filesystem::path& dll, const std::filesystem::path& project);
    void SetPlaying(bool playing);
    void Render(const RECT& area, const Camera& camera, const Scene& scene);
private:
    bool m_Playing{};
    void (*m_SetPlaying)(int){};
    HWND m_Window{};
    HMODULE m_Module{};
    bool m_Initialized{};
    RECT m_LastArea{};
    bool m_AreaVisible{};
    void (*m_SetComparison)(int){};
    int (*m_Tick)(){};
    int (*m_Shutdown)(){};
    int (*m_Update)(const RenderCamera*, const RenderEntity*, uint32_t){};
    std::vector<RenderEntity> m_Entities;
};
}
