// F0 acceptance application: window + DX12 device + swapchain + DXC + renderer, no editor.
// Renders a lit, rotating scene. `SzSandbox.exe --frames 120` exits with code 0 after 120 frames (smoke test).
#include "SzPlatform/Window.h"
#include "SzPlatform/Paths.h"
#include "SzRHI/SwapChain.h"
#include "SzShader/ShaderCompiler.h"
#include "SzRenderer/SceneRenderer.h"
#include <objbase.h>

using namespace sz;

static int Run(int argc, char** argv) {
    int maxFrames = -1; bool debugLayer =
#ifdef NDEBUG
        false;
#else
        true;
#endif
    std::string sm;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--frames" && i + 1 < argc) maxFrames = std::atoi(argv[++i]);
        else if (a == "--debug-layer") debugLayer = true;
        else if (a == "--no-debug-layer") debugLayer = false;
        else if (a == "--sm" && i + 1 < argc) sm = argv[++i];
    }
    Logger::Get().SetFile(PathToUtf8(GetUserDataDir() / "sandbox.log"));
    SZ_INFO("Sandbox", "SzEngine Next sandbox (F0)");

    Window window;
    if (!window.Create(L"SzEngine Next - Sandbox (F0)", 1280, 720)) return 2;
    rhi::DeviceDesc dd; dd.enableDebugLayer = debugLayer;
    auto device = rhi::Device::Create(dd);
    rhi::SwapChain swap(*device, window.Handle(), window.Width(), window.Height());

    ShaderCompiler compiler;
    if (auto r = compiler.Initialize(GetExecutableDir()); !r) { SZ_ERROR("Sandbox", "{}", r.error()); MessageBoxA(nullptr, r.error().c_str(), "SzSandbox", MB_ICONERROR); return 3; }
    compiler.SetShaderModel(!sm.empty() ? sm : (device->Info().shaderModel >= D3D_SHADER_MODEL_6_6 ? "6_6" : "6_0"));
    SceneRenderer renderer(*device, compiler, GetExecutableDir() / "Shaders");

    ComponentRegistry registry; RegisterBuiltinComponents(registry);
    Scene scene(&registry);
    auto add = [&](const char* name, BuiltinMesh m, Vec3 pos, Vec3 scale, Vec4 color) {
        GameObject* o = scene.Create(name);
        static_cast<MeshFilter*>(scene.AddComponent(o, "MeshFilter"))->mesh = m;
        static_cast<MeshRenderer*>(scene.AddComponent(o, "MeshRenderer"))->baseColor = color;
        o->GetTransform().localPosition = pos; o->GetTransform().localScale = scale;
        return o;
    };
    GameObject* cube = add("Cube", BuiltinMesh::Cube, {-1.2f, 0.5f, 0}, {1, 1, 1}, {0.85f, 0.25f, 0.2f, 1});
    add("Sphere", BuiltinMesh::Sphere, {1.2f, 0.5f, 0}, {1, 1, 1}, {0.2f, 0.45f, 0.85f, 1});
    add("Floor", BuiltinMesh::Plane, {0, 0, 0}, {1, 1, 1}, {0.55f, 0.55f, 0.55f, 1});
    scene.AddComponent(scene.Create("Sun"), "Light");

    int frame = 0; float angle = 0;
    while (window.PumpMessages()) {
        if (window.CloseRequested()) break;
        if (window.IsMinimized()) { Sleep(30); continue; }
        try {
            if ((UINT)window.Width() != swap.Width() || (UINT)window.Height() != swap.Height()) swap.Resize(window.Width(), window.Height());
            device->BeginFrame();
            angle += 0.7f;
            cube->GetTransform().localEuler = {0, angle, 0};
            UINT w = swap.Width(), h = swap.Height();
            ViewTarget& target = renderer.AcquireTarget(0, w, h);
            RenderView rv;
            rv.cameraPos = {0, 2.2f, -5.5f};
            rv.view = LookAtLH(rv.cameraPos, {0, 0.6f, 0}, {0, 1, 0});
            rv.proj = PerspectiveLH(60.0f * kDeg2Rad, (float)w / (float)h, 0.05f, 500.0f);
            renderer.Render(scene, rv, target);

            ID3D12GraphicsCommandList* cmd = device->Cmd();
            if (target.color->Width() == w && target.color->Height() == h) {
                target.color->Transition(cmd, D3D12_RESOURCE_STATE_COPY_SOURCE);
                swap.Transition(cmd, D3D12_RESOURCE_STATE_COPY_DEST);
                cmd->CopyResource(swap.BackBuffer(), target.color->Resource());
            }
            swap.TransitionToPresent(cmd);
            device->Submit();
            swap.Present(true);
            device->EndFrame();
        } catch (const rhi::DeviceRemovedError& e) {
            SZ_ERROR("Sandbox", "Device removed: {}", e.what());
            MessageBoxA(nullptr, e.what(), "SzSandbox - GPU device removed", MB_ICONERROR);
            return 4;
        }
        if (maxFrames > 0 && ++frame >= maxFrames) break;
    }
    device->WaitIdle();
    SZ_INFO("Sandbox", "Exit after {} frames", frame);
    return 0;
}

int main(int argc, char** argv) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    int rc;
    try { rc = Run(argc, argv); }
    catch (const std::exception& e) { SZ_ERROR("Sandbox", "Fatal: {}", e.what()); MessageBoxA(nullptr, e.what(), "SzSandbox - fatal error", MB_ICONERROR); rc = 1; }
    CoUninitialize();
    return rc;
}
