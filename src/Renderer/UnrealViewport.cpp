#include "Renderer/UnrealViewport.hpp"
#include "Camera/Camera.hpp"
#include "Scene/Scene.hpp"
#include <glm/gtc/quaternion.hpp>
#include <cstdlib>
#include <stdexcept>

namespace MyEngine {
namespace {
using WindowProc = LRESULT (*)(HWND,UINT,WPARAM,LPARAM);
LRESULT CALLBACK ViewportProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    auto proc = reinterpret_cast<WindowProc>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if (msg == WM_NCHITTEST && !GetPropW(hwnd,L"MyEnginePlaying")) return HTTRANSPARENT;
    return proc ? proc(hwnd,msg,w,l) : DefWindowProcW(hwnd,msg,w,l);
}
template<class F> F Symbol(HMODULE dll, const char* name)
{
    auto function = GetProcAddress(dll,name);
    if (!function) throw std::runtime_error(std::string("Missing Unreal runtime export: ") + name);
    return reinterpret_cast<F>(function);
}
void ToUnreal(float* dst, glm::vec3 v, float units = 1)
{
    dst[0] = -v.z*units; dst[1] = v.x*units; dst[2] = v.y*units;
}
}

void LaunchUnrealDemo(UnrealDemo demo)
{
    const std::filesystem::path project = MYENGINE_DEMO_PROJECT;
    if (!std::filesystem::is_regular_file(project))
        throw std::runtime_error("MyEngineDemos.uproject is missing.");

    const wchar_t* overrideEditor = _wgetenv(L"MYENGINE_UNREAL_EDITOR");
    const wchar_t* programFiles = _wgetenv(L"ProgramFiles");
    const auto editor = overrideEditor && *overrideEditor
        ? std::filesystem::path(overrideEditor)
        : std::filesystem::path(programFiles ? programFiles : L"C:/Program Files") /
            L"Epic Games/UE_5.8/Engine/Binaries/Win64/UnrealEditor.exe";
    if (!std::filesystem::is_regular_file(editor))
        throw std::runtime_error("Unreal Editor 5.8 is missing. Set MYENGINE_UNREAL_EDITOR to UnrealEditor.exe.");

    const wchar_t* map = L"/Game/ThirdPerson/Lvl_ThirdPerson -game -windowed -ResX=1280 -ResY=720";
    if (demo == UnrealDemo::TimeOfDay) map = L"/Game/Demos/TimeOfDay_Default";
    if (demo == UnrealDemo::Basic) map = L"/Game/Demos/Template_Default";
    auto command = L"\"" + editor.wstring() + L"\" \"" + project.wstring() + L"\" " + map + L" -dx12";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(editor.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
            editor.parent_path().c_str(), &startup, &process))
        throw std::runtime_error("Could not launch Unreal Editor (Windows error " + std::to_string(GetLastError()) + ").");
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
}

void UnrealViewport::Open(HWND parent, const std::filesystem::path& dll, const std::filesystem::path& project)
{
    const auto path = std::filesystem::absolute(dll);
    m_Module = LoadLibraryExW(path.c_str(),nullptr,LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!m_Module) throw std::runtime_error("Cannot load Unreal runtime DLL (Windows error " + std::to_string(GetLastError()) + ")");
    auto init = Symbol<int (*)(HINSTANCE,HWND,const wchar_t*)>(m_Module,"UELibrary_InitW");
    auto proc = Symbol<WindowProc>(m_Module,"UELibrary_WndProc");
    m_Tick = Symbol<decltype(m_Tick)>(m_Module,"UELibrary_Tick");
    m_Shutdown = Symbol<decltype(m_Shutdown)>(m_Module,"UELibrary_Shutdown");
    m_Update = Symbol<decltype(m_Update)>(m_Module,"MyEngine_UpdateScene");
    m_SetComparison = Symbol<decltype(m_SetComparison)>(m_Module,"MyEngine_SetComparison");
    m_SetPlaying = Symbol<decltype(m_SetPlaying)>(m_Module,"MyEngine_SetPlaying");
    HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSW cls{};
    cls.hInstance = instance;
    cls.lpfnWndProc = ViewportProc;
    cls.lpszClassName = L"MyEngineUnrealViewport";
    if (!RegisterClassW(&cls) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)
        throw std::runtime_error("Could not register Unreal viewport");
    m_Window = CreateWindowExW(WS_EX_NOACTIVATE,cls.lpszClassName,L"",WS_CHILD|WS_CLIPSIBLINGS,
        0,0,800,600,parent,nullptr,instance,nullptr);
    if (!m_Window) throw std::runtime_error("Could not create Unreal viewport");
    SetWindowLongPtrW(m_Window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(proc));
    const auto args = L"\"" + std::filesystem::absolute(project).wstring() +
        L"\" /Engine/Maps/Entry -game -windowed -dx12 -nosplash -nosound -unattended -NoScreenMessages -basedir=\"" +
        path.parent_path().wstring() + L"\"";
    if (init(instance,m_Window,args.c_str()) != 0) throw std::runtime_error("Unreal runtime initialization failed");
    m_Initialized = true;
}

UnrealViewport::~UnrealViewport()
{
    if (m_Initialized) m_Shutdown();
    if (IsWindow(m_Window)) {
        SetWindowLongPtrW(m_Window,GWLP_USERDATA,0);
        DestroyWindow(m_Window);
    }
    if (m_Module) FreeLibrary(m_Module);
}

void UnrealViewport::SetPlaying(bool playing)
{
    if (playing == m_Playing) return;
    m_Playing = playing;
    m_SetPlaying(playing);
    if (playing) {
        SetPropW(m_Window,L"MyEnginePlaying",reinterpret_cast<HANDLE>(1));
        SetFocus(m_Window);
    } else {
        RemovePropW(m_Window,L"MyEnginePlaying");
        ClipCursor(nullptr);
        SetFocus(GetParent(m_Window));
    }
}

void UnrealViewport::Render(const RECT& area, const Camera& camera, const Scene& scene)
{
    const int width = area.right-area.left, height = area.bottom-area.top;
    if (width <= 0 || height <= 0) {
        if (m_AreaVisible) ShowWindow(m_Window,SW_HIDE);
        m_AreaVisible = false;
        return;
    }
    if (!m_AreaVisible || !EqualRect(&area,&m_LastArea)) {
        SetWindowPos(m_Window,HWND_TOP,area.left,area.top,width,height,SWP_NOACTIVATE|SWP_SHOWWINDOW);
        m_LastArea = area;
        m_AreaVisible = true;
    }
    m_SetComparison(scene.IsTimeOfDay() ? 2 : static_cast<int>(scene.IsLightingSky()));
    RenderCamera view{};
    ToUnreal(view.position,camera.GetPosition(),100);
    ToUnreal(view.forward,camera.GetForward());
    const auto projection = camera.GetProjectionMatrix();
    view.horizontalFov = glm::degrees(2.0f*atanf(1.0f/projection[0][0]));
    view.orthoWidth = camera.IsOrthographic() ? 200.0f/projection[0][0] : 0.0f;
    m_Entities.clear();
    for (const auto& source : scene.GetEntities()) {
        RenderEntity e{};
        e.kind = source.IsLight ? 2u : static_cast<uint32_t>(source.Geometry);
        e.visible = source.Visible;
        ToUnreal(e.position,source.Transform.Position,100);
        const auto scale = source.Transform.Scale;
        e.scale[0]=scale.z; e.scale[1]=scale.x; e.scale[2]=scale.y;
        const auto angles = glm::radians(source.Transform.Rotation);
        auto q = glm::angleAxis(angles.x,glm::vec3(1,0,0))*glm::angleAxis(angles.y,glm::vec3(0,1,0))*
            glm::angleAxis(angles.z,glm::vec3(0,0,1));
        if (source.IsLight)
            q = glm::angleAxis(angles.y,glm::vec3(0,1,0))*glm::angleAxis(angles.x,glm::vec3(1,0,0));
        e.rotation[0]=q.z; e.rotation[1]=-q.x; e.rotation[2]=-q.y; e.rotation[3]=q.w;
        for (int channel=0; channel<3; ++channel) {
            const auto c = source.Color[channel];
            e.color[channel] = c <= 0.04045f ? c/12.92f : powf((c+0.055f)/1.055f,2.4f);
        }
        e.roughness=source.Roughness; e.metallic=source.Metallic;
        e.lightIntensity=source.LightIntensity; e.sourceAngle=source.SourceAngleDegrees;
        m_Entities.push_back(e);
    }
    if (m_Update(&view,m_Entities.data(),static_cast<uint32_t>(m_Entities.size())) < 0 || m_Tick()!=0)
        throw std::runtime_error("Unreal viewport update failed");
}
}
