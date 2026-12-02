#include "SzEditor/EditorApp.h"
#include "../../../src/Core/Application.hpp"
#include "../../../src/Scene/MaterialAsset.hpp"
#include "../../../src/Renderer/Graph/KepkockaGraf.hpp"
#include <unordered_map>
#include <shellapi.h>
#include "SzEditor/GamePackage.h"
#include "SzEditor/GameVault.h"
#include "../../../src/Core/PackagedPath.hpp"
#include "SzEditor/EditorActions.h"
#include "SzEditor/HierarchyPanel.h"
#include "SzEditor/InspectorPanel.h"
#include "SzEditor/ProjectPanel.h"
#include "SzEditor/ConsolePanel.h"
#include "SzEditor/SceneViewPanel.h"
#include "SzEditor/Icons.h"
#include "SzPlatform/Paths.h"
#include "SzPlatform/FileDialog.h"
#include <objbase.h>
#include <cstring>
#include <fstream>
#include <locale>
#include <algorithm>
#include <cmath>
#include <d3d12sdklayers.h>

namespace sz::editor {
namespace {
std::wstring Widen(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0'); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
void CopyToBuf(char* dst, size_t cap, const std::string& s) { std::strncpy(dst, s.c_str(), cap - 1); dst[cap - 1] = 0; }

void LinkAssetTree(const fs::path& source, const fs::path& destination,
                   std::string_view requiredExtension = {}, std::string_view excludedExtension = {}) {
    std::error_code ec;
    if (!fs::is_directory(source, ec)) return;
    fs::create_directories(destination, ec);
    if (ec) return;
    for (fs::recursive_directory_iterator it(source, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (!it->is_regular_file(ec)) continue;
        const auto ext = ToLowerAscii(PathToUtf8(it->path().extension()));
        if (!requiredExtension.empty() && ext != requiredExtension) continue;
        if (!excludedExtension.empty() && ext == excludedExtension) continue;
        const auto relative = it->path().lexically_relative(source);
        const fs::path target = destination / relative;
        fs::create_directories(target.parent_path(), ec);
        if (ec) { ec.clear(); continue; }
        if (fs::exists(target, ec)) continue;
        fs::create_hard_link(it->path(), target, ec);
        if (ec) {
            ec.clear();
            fs::copy_file(it->path(),target,fs::copy_options::skip_existing,ec);
            if (ec) { SZ_WARN("Assets", "Could not seed engine asset '{}': {}", PathToUtf8(relative),ec.message()); ec.clear(); }
        }
    }
}

void SeedDefaultProjectAssets(const fs::path& projectRoot) {
#ifdef SZ_EDITOR_ENGINE_ROOT
    const fs::path engineRoot = SZ_EDITOR_ENGINE_ROOT;
    LinkAssetTree(engineRoot / "assets" / "Materials", projectRoot / "Assets" / "Materials");
    LinkAssetTree(engineRoot / "assets" / "BMWSunset", projectRoot / "Assets" / "Models", ".meshpack");
    LinkAssetTree(engineRoot / "assets" / "BMWSunset", projectRoot / "Assets" / "Textures", {}, ".meshpack");
    LinkAssetTree(engineRoot / "shaders", projectRoot / "Assets" / "Shaders", ".hlsl");
#else
    (void)projectRoot;
#endif
}
}

// ------------------------------------------------------------------ lifecycle
int EditorApp::Run(const EditorOptions& o) {
    int frames = 0;
    m_collectFrameStats = o.frameStats;
    m_warmupFrames=o.warmupFrames;
    m_frameStatsFile=o.frameStatsFile;
    m_asyncCapture=o.asyncCapture;
    try {
        Initialize(o);
        if (!o.exportWindowsDirectory.empty()) {
            if (m_playerBuild || o.startupScene.empty())
                throw std::runtime_error("--export-windows requires the editor and an explicit --scene");
            const bool ok = ExportWindowsTo(fs::absolute(o.exportWindowsDirectory), false);
            Shutdown();
            return ok ? 0 : 6;
        }
        while (m_window.PumpMessages()) {
            if (m_window.CloseRequested()) { m_window.ClearCloseRequest(); Guard([this] { m_window.Quit(); }); }
            if (m_window.IsMinimized()) { Sleep(30); continue; }
            fs::path capture;
            if(o.sunSweepStart>=-90.0f && o.sunSweepEnd>=-90.0f && o.maxFrames>0){
                const int sweepFrames=std::max(o.captureSequence,1);
                const int sweepStart=std::max(o.maxFrames-sweepFrames,0);
                const float t=std::clamp(float(frames-sweepStart)/float(std::max(sweepFrames-1,1)),0.0f,1.0f);
                const float elevation=o.sunSweepStart+(o.sunSweepEnd-o.sunSweepStart)*t;
                if(o.sunTransformSweep){
                    m_ctx.sunElevationOverride=-999.0f;
                    m_ctx.scene->ForEach([&](GameObject& object){
                        if(object.name=="Sun") if(auto* transform=object.Get<Transform>()) transform->localEuler.x=elevation;
                    });
                }else m_ctx.sunElevationOverride=elevation;
            }
            const int remaining=o.maxFrames-frames;
            if(remaining==1)capture=o.capturePath;
            else if(o.captureSequence>0&&remaining>1&&remaining<=o.captureSequence)
                capture=o.capturePath.parent_path()/(o.capturePath.stem().wstring()+L"-frame-"+std::to_wstring(frames+1)+o.capturePath.extension().wstring());
            Frame(capture);
            if (o.maxFrames > 0 && ++frames >= o.maxFrames) break;
        }
        FlushCaptures();
        ReportFrameStats();
        Shutdown();
        return m_captureFailed ? 5 : 0;
    } catch (const rhi::DeviceRemovedError& e) {
        SZ_ERROR("Editor", "GPU device removed: {}", e.what());
        if(m_device){try{m_device->CheckDeviceRemoved();}catch(const rhi::DeviceRemovedError&) {}}
        TryRecoverySave();
        if(o.maxFrames<=0)MessageBoxA(nullptr, (std::string(e.what()) + "\n\nThe scene was written to Library/Recovery.szscene if a project was open.").c_str(), "SzEngine - GPU device removed", MB_ICONERROR);
        return 4;
    } catch (const std::exception& e) {
        SZ_ERROR("Editor", "Fatal error: {}", e.what());
        TryRecoverySave();
        if(o.maxFrames<=0)MessageBoxA(nullptr, e.what(), "SzEngine - fatal error", MB_ICONERROR);
        return 1;
    }
}

void EditorApp::Initialize(const EditorOptions& o) {
    fs::path userDir = GetUserDataDir();
    std::error_code ec; fs::create_directories(userDir / "Logs", ec);
    m_logFile = PathToUtf8(userDir / "Logs" / "editor.log");
    Logger::Get().SetFile(m_logFile);
    SZ_INFO("Editor", "SzEngine Next editor (F1) starting. Log: {}", m_logFile);
    m_vsync = o.vsync;
    m_automationRun = o.maxFrames>=0 || !o.capturePath.empty();
    m_forceSunAnimation = o.animateSun;
    m_ctx.animateSun = o.animateSun;
    m_ctx.sunCycleMinutes = std::clamp(o.sunCycleMinutes,2.0f,60.0f);
    m_environmentTimeOffset = std::clamp(double(o.renderTimeOffset),0.0,86400.0);
    m_environmentAnimationSeconds = m_environmentTimeOffset;
    m_ctx.physicalAtmosphere = o.atmosphereMode != 0;
    m_ctx.sunElevationOverride = o.sunElevationOverride;
    m_ctx.toneMapping = o.toneMapping >= 0 ? o.toneMapping : 1;
    m_ctx.nativeMsaa = o.msaa > 0 ? o.msaa : 4;
    m_ctx.nativeShadows = o.shadows;
    m_ctx.sunContactShadows=o.sunContactShadows;
    m_ctx.taaEnabled=o.taaEnabled;
    m_ctx.legacySunProjection=o.legacySunProjection;
    m_ctx.comparisonFreeze=o.comparisonFreeze;
    m_captureViewport=o.captureViewport;
    m_ctx.nativeInstancing=o.instancing;
    m_ctx.nativeMotionDebug=o.motionDebug;
    m_ctx.nativeGBufferDebug=o.gBufferDebug;
    m_ctx.ddgi=o.ddgi;
    wchar_t modulePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr,modulePath,MAX_PATH);
    const auto legacyVault = fs::path(modulePath).replace_extension(".szgame");
    auto vault = GetExecutableDir() / "SzContent" / legacyVault.filename();
    if (!fs::is_regular_file(vault)) vault = legacyVault;
    if (!fs::is_regular_file(vault)) vault = GetExecutableDir() / "GameContent.file";
    if (!fs::is_regular_file(vault)) vault = GetExecutableDir() / "GameContent.szvault";
    auto runtimeRoot = GetExecutableDir();
    if (fs::is_regular_file(vault)) {
        wchar_t temp[MAX_PATH], directory[MAX_PATH];
        const DWORD length=GetTempPathW(MAX_PATH,temp);
        if (!length || length>=MAX_PATH || !GetTempFileNameW(temp,L"szg",0,directory))
            throw std::runtime_error("Could not allocate game cache");
        fs::remove(directory);
        runtimeRoot=directory;
        fs::create_directory(runtimeRoot);
        m_runtimeCache=runtimeRoot;
        GameVault(runtimeRoot,vault,false);
        MyEngine::PackagedRoot=runtimeRoot;
    }
    const auto package = runtimeRoot / "SzData" / "Content.szpak";
    m_playerBuild = fs::is_regular_file(package);

    m_ctx.renderWidth=o.renderWidth;
    m_ctx.renderHeight=o.renderHeight;
    if (!m_window.Create(L"SzEngine Next", 1600, 900)) throw std::runtime_error("Window creation failed");
    rhi::DeviceDesc dd; dd.enableDebugLayer = o.debugLayer; dd.enableGpuValidation = o.gpuValidation;
    m_device = rhi::Device::Create(dd);
    m_swap = std::make_unique<rhi::SwapChain>(*m_device, m_window.Handle(), m_window.Width(), m_window.Height());

    if (auto r = m_compiler.Initialize(GetExecutableDir()); !r) throw std::runtime_error(r.error());
    m_shaderModelInUse = !o.shaderModel.empty() ? o.shaderModel : (m_device->Info().shaderModel >= D3D_SHADER_MODEL_6_6 ? "6_6" : "6_0");
    m_compiler.SetShaderModel(m_shaderModelInUse);
    m_renderer = std::make_unique<SceneRenderer>(*m_device, m_compiler, runtimeRoot / "Shaders");

    m_imgui.Init(m_window.Handle(), *m_device, rhi::SwapChain::kFormat);
    m_window.messageHook = [this](HWND h, UINT m, WPARAM w, LPARAM l) { return m_imgui.HandleMessage(h, m, w, l); };

    RegisterBuiltinComponents(m_ctx.registry);
    m_ctx.device = m_device.get(); m_ctx.renderer = m_renderer.get(); m_ctx.hwnd = m_window.Handle();
    m_ctx.scene = std::make_unique<Scene>(&m_ctx.registry);
    BuildDefaultScene(*m_ctx.scene);
    m_ctx.requestOpenScene = [this](const std::string& rel) { Guard([this, rel] { OpenSceneFile(m_ctx.assets.AbsPath(rel)); }); };

    auto hierarchy=std::make_unique<HierarchyPanel>(); m_hierarchyPanel=hierarchy.get(); m_panels.push_back(std::move(hierarchy));
    m_panels.push_back(std::make_unique<InspectorPanel>());
    auto sv = std::make_unique<SceneViewPanel>(); m_sceneView = sv.get(); m_panels.push_back(std::move(sv));
    auto project = std::make_unique<ProjectPanel>(); m_projectPanel = project.get(); m_panels.push_back(std::move(project));
    m_panels.push_back(std::make_unique<ConsolePanel>());

    m_window.onFilesDropped = [this](std::vector<fs::path> files, POINT pt) {
        if (!m_ctx.hasProject) return;
        if (m_ctx.projectPanelRect.Contains((float)pt.x, (float)pt.y)) {
            for (auto& f : files) { auto r = m_ctx.assets.Import(f, m_ctx.currentFolder); if (r) SZ_INFO("Assets", "Imported '{}' -> {}", PathToUtf8(f), r.value()); else SZ_ERROR("Assets", "Import failed: {}", r.error()); }
        } else SZ_WARN("Editor", "{} file(s) dropped outside the Project panel. Drop onto the Project panel to import; instantiating models in the scene comes with the importers in phase F2.", files.size());
    };

    constexpr std::string_view kEditorLayoutVersion = "3";
    const fs::path layoutVersionPath = userDir / "LayoutVersion.txt";
    const auto savedLayoutVersion = ReadTextFile(layoutVersionPath);
    const bool needsLayoutMigration = !savedLayoutVersion || savedLayoutVersion.value() != kEditorLayoutVersion;
    m_hasSavedLayout = !needsLayoutMigration && m_imgui.LoadIni(userDir / "Current.ini");
    if (needsLayoutMigration) {
        m_resetLayout = true;
        const auto writeVersion = WriteTextFileAtomic(layoutVersionPath, kEditorLayoutVersion);
        if (!writeVersion) SZ_WARN("Editor", "Could not update layout version: {}", writeVersion.error());
    }
    if (m_playerBuild) {
        m_renderer->SetProjectRoot(runtimeRoot/"SzData");
        m_ctx.project.root = runtimeRoot;
        auto loaded = ReadGamePackage(*m_ctx.scene, package);
        if (!loaded) throw std::runtime_error(loaded.error());
        m_ctx.standaloneGame = true;
        m_sceneView->StartPlay(m_ctx);
        if(!o.previewMaterial.empty()) m_ctx.selectedAssetPath=o.previewMaterial;
    m_initialized = true;
        return;
    }
    if(!m_automationRun && o.exportWindowsDirectory.empty()) LoadPrefs();
    if(o.vsyncExplicit) m_vsync=o.vsync;
    if (o.toneMapping >= 0) m_ctx.toneMapping = o.toneMapping;
    if (o.atmosphereMode >= 0) m_ctx.physicalAtmosphere = o.atmosphereMode==1;
    const fs::path defaultProject=fs::path(SZ_EDITOR_DEFAULT_PROJECT)/"My Project";
    fs::path proj = !o.projectPath.empty() ? o.projectPath : (m_lastProjectPath.empty() ? fs::path() : PathFromUtf8(m_lastProjectPath));
    if (o.projectPath.empty() && !proj.empty()) {
        const fs::path previousBuildProject=GetExecutableDir().parent_path().parent_path()/"Projects"/"My Project";
        if (proj.lexically_normal()==previousBuildProject.lexically_normal() &&
            !fs::exists(defaultProject,ec) && fs::exists(proj,ec)) {
            fs::create_directories(defaultProject.parent_path(),ec);
            ec.clear();
            fs::copy(proj,defaultProject,fs::copy_options::recursive,ec);
            if (!ec) { proj=defaultProject; m_lastProjectPath=PathToUtf8(defaultProject); }
            else SZ_WARN("Project","Could not copy the old default project into the engine workspace: {}",ec.message());
        }
    }
    bool opened = !proj.empty() && OpenProject(proj);
    if (!opened) {
        fs::path def = defaultProject;
        SZ_INFO("Editor", "No project to open; using default project at {}", PathToUtf8(def));
        if (fs::exists(def / "My Project.szproj", ec)) { SeedDefaultProjectAssets(def); OpenProject(def); }
        else CreateNewProject(fs::path(SZ_EDITOR_DEFAULT_PROJECT), "My Project");
    }
    if (!o.startupScene.empty() && !OpenSceneFile(fs::absolute(o.startupScene)))
        throw std::runtime_error("Could not open startup scene");
    if (o.openBMW) {
        NewScene();
        m_renderer->PopulateBMW(*m_ctx.scene);
        m_sceneView->UseBMWCamera();
        m_hierarchyPanel->ExpandBMWPartsOnce();
        m_ctx.scene->ForEach([&](GameObject& object) {
            const auto* surface = object.Get<NativeSurface>();
            if (surface && surface->mesh == NativeMesh::BMW && surface->carPart == 1) m_ctx.selection.Set(object.id);
        });
        m_ctx.scene->name = "BMW Daylight";
        std::error_code sceneError;
        fs::create_directories(m_ctx.assets.AbsPath("Assets/Scenes"),sceneError);
        m_ctx.scenePath = m_ctx.assets.AbsPath("Assets/Scenes/BMW Daylight.szscene");
        SaveScene();
        m_ctx.currentFolder = "Assets/Materials";
        m_projectPanel->FocusNextFrame();
    }
    if (o.openGTADemo) {
        NewScene();
        m_renderer->PopulateGTADemo(*m_ctx.scene);
        m_sceneView->UseGTACamera();
        m_hierarchyPanel->ExpandBMWPartsOnce();
        std::error_code sceneError;
        fs::create_directories(m_ctx.assets.AbsPath("Assets/Scenes"), sceneError);
        m_ctx.scenePath = m_ctx.assets.AbsPath("Assets/Scenes/GTA VI Leonida Demo.szscene");
        SaveScene();
    }
    if (o.openPalmShowcase) {
        const auto existing=m_ctx.assets.AbsPath("Assets/Scenes/BMW 2002 - Palm Showcase.szscene");
        if(fs::exists(existing)){
            if(!OpenSceneFile(existing))throw std::runtime_error("Could not open saved BMW Palm Showcase scene");
            m_hierarchyPanel->ExpandBMWPartsOnce();
        }else{
        NewScene();
        m_renderer->PopulateBMWPalmShowcase(*m_ctx.scene);
        m_sceneView->UsePalmShowcaseCamera();
        m_hierarchyPanel->ExpandBMWPartsOnce();
        std::error_code sceneError;
        fs::create_directories(m_ctx.assets.AbsPath("Assets/Scenes"), sceneError);
        m_ctx.scenePath = m_ctx.assets.AbsPath("Assets/Scenes/BMW 2002 - Palm Showcase.szscene");
        SaveScene();
        }
        m_ctx.currentFolder = "Assets/Materials/BMW Palm Showcase";
        m_projectPanel->FocusNextFrame();
    }
    if (m_ctx.scene && (m_ctx.scene->name=="BMW 2002 - Palm Showcase" || m_ctx.scene->name=="Cinematic Car Test"))
        m_sceneView->UsePalmShowcaseCamera();    if (m_ctx.scene && m_ctx.scene->name=="PBR Material Laboratory") m_sceneView->UsePBRLaboratoryCamera();
    if(o.stressObjects>0){
        NewScene();m_ctx.scene->Clear();
        m_ctx.scene->name="Renderer stress - "+std::to_string(o.stressObjects);
        auto* sun=m_ctx.scene->Create("Sun");sun->GetTransform().localEuler={45,35,0};
        auto* directional=static_cast<Light*>(m_ctx.scene->AddComponent(sun,"Light"));
        directional->intensity=5.0f;directional->color={1,1,1,1};
        const int side=static_cast<int>(std::ceil(std::sqrt(double(o.stressObjects))));
        constexpr int chunkSide=16;const float span=float(side)*8.0f;
        auto* ground=m_ctx.scene->Create("Ground");
        ground->GetTransform().localPosition={0,-0.5f,0};ground->GetTransform().localScale={span+32,1,span+32};
        m_ctx.scene->AddComponent(ground,"MeshFilter");
        static_cast<MeshRenderer*>(m_ctx.scene->AddComponent(ground,"MeshRenderer"))->baseColor={0.24f,0.26f,0.28f,1};
        for(int z=0;z<side;z+=chunkSide)for(int x=0;x<side;x+=chunkSide){
            auto* chunk=m_ctx.scene->Create("Cell "+std::to_string(x/chunkSide)+":"+std::to_string(z/chunkSide));
            for(int dz=0;dz<chunkSide&&z+dz<side;++dz)for(int dx=0;dx<chunkSide&&x+dx<side;++dx){
                int index=(z+dz)*side+x+dx;if(index>=o.stressObjects)continue;
                auto* obj=m_ctx.scene->Create("Instance "+std::to_string(index),chunk);
                const float height=1.0f+float((index*17u)%11u)*0.6f;
                obj->GetTransform().localPosition={(float(x+dx)-float(side-1)*0.5f)*8.0f,height*0.5f,(float(z+dz)-float(side-1)*0.5f)*8.0f};
                obj->GetTransform().localScale={2.0f,height,2.0f};
                m_ctx.scene->AddComponent(obj,"MeshFilter");
                static_cast<MeshRenderer*>(m_ctx.scene->AddComponent(obj,"MeshRenderer"))->baseColor={0.48f,0.51f,0.55f,1};
            }
        }
        const int lightSide=std::max(1,static_cast<int>(std::ceil(std::sqrt(double(o.stressLights)))));
        for(int i=0;i<o.stressLights;++i){
            auto* lamp=m_ctx.scene->Create("Stress light "+std::to_string(i));
            const float x=(float(i%lightSide)-float(lightSide-1)*.5f)*3.0f;
            const float z=-span*.5f+float(i/lightSide)*3.0f;
            lamp->GetTransform().localPosition={x,4.5f,z};
            auto* light=static_cast<Light*>(m_ctx.scene->AddComponent(lamp,"Light"));
            light->type=LightType::Point;light->range=8.0f;light->intensity=3.0f;
            light->color=i%3==0?Vec4{1,.78f,.56f,1}:i%3==1?Vec4{.6f,.8f,1,1}:Vec4{1,1,1,1};
        }
        m_sceneView->UseStressCamera(span);
        SZ_INFO("Perf","Generated editable stress scene: {} requested instances, {} objects",o.stressObjects,m_ctx.scene->Count());
    }
    if(o.redSunTest){
        bool found=false;
        m_ctx.scene->ForEach([&](GameObject& object){
            if(found||!object.active||object.editorHidden)return;
            if(auto* light=object.Get<Light>(); light&&light->enabled&&light->type==LightType::Directional){
                light->color={1,0,0,1};found=true;
            }
        });
        if(!found)throw std::runtime_error("Red sunlight diagnostic: no active directional light");
        if(m_ctx.scene->name=="BMW Daylight")m_sceneView->UseBMWCamera();
        SZ_INFO("Renderer","Red sunlight diagnostic: RGB 1,0,0 (in memory only)");
    }
    if(o.paintCloseup){
        m_sceneView->UseBMWPaintCloseupCamera();
        SZ_INFO("Renderer","BMW paint close-up diagnostic camera active");
    }
    if (o.startPlaying) m_sceneView->StartPlay(m_ctx);
    if(!o.previewMaterial.empty()) m_ctx.selectedAssetPath=o.previewMaterial;
    m_initialized = true;
}

void EditorApp::Shutdown() {
    if (!m_initialized) return;
    m_device->WaitIdle();
    if (!m_playerBuild && !m_automationRun) {
        m_imgui.SaveIni(GetUserDataDir() / "Current.ini");
        SavePrefs();
    }
    m_imgui.Shutdown();
    m_panels.clear();
    m_ctx.scene.reset();
    m_renderer.reset();
    m_swap.reset();
    if (!m_runtimeCache.empty()) {
        std::error_code ignored;
        fs::remove_all(m_runtimeCache,ignored);
    }
    m_initialized = false;
    SZ_INFO("Editor", "Shutdown complete");
}

void EditorApp::TryRecoverySave() {
    if (!m_ctx.hasProject || !m_ctx.scene) return;
    auto r = SaveSceneFile(*m_ctx.scene, m_ctx.project.root / "Library" / "Recovery.szscene");
    if (r) SZ_WARN("Editor", "Recovery scene written to Library/Recovery.szscene"); else SZ_ERROR("Editor", "Recovery save failed: {}", r.error());
}

// ------------------------------------------------------------------ frame
void EditorApp::Frame(const fs::path& capture) {
    const auto frameStart = std::chrono::steady_clock::now();
    for (auto& fn : m_deferred) fn();                      // actions requested by the previous frame's UI (scene/project swaps)
    m_deferred.clear();
    if (m_ctx.animateClouds && m_lastEnvironmentAnimationTick.time_since_epoch().count()) {
        const double dt = std::chrono::duration<double>(frameStart - m_lastEnvironmentAnimationTick).count();
        m_environmentAnimationSeconds += std::clamp(dt, 0.0, 0.1);
    }
    m_lastEnvironmentAnimationTick = frameStart;
    if (m_ctx.animateSun) {
        if (m_lastSunAnimationTick.time_since_epoch().count()) {
            const double dt = std::chrono::duration<double>(frameStart - m_lastSunAnimationTick).count();
            m_sunAnimationSeconds += std::clamp(dt, 0.0, 0.1);
        }
        m_lastSunAnimationTick = frameStart;
        const double cycleSeconds = std::max(double(m_ctx.sunCycleMinutes) * 60.0, 60.0);
        const double phase = 3.335 + m_sunAnimationSeconds * (6.283185307179586 / cycleSeconds);
        m_ctx.sunElevationOverride = static_cast<float>(15.0 + 40.0 * std::sin(phase));
    } else {
        m_lastSunAnimationTick = {};
    }
    if (!m_pendingLayoutLoad.empty()) { m_imgui.LoadIni(LayoutsDir() / PathFromUtf8(m_pendingLayoutLoad + ".ini")); m_pendingLayoutLoad.clear(); m_hasSavedLayout = true; }
    if ((UINT)m_window.Width() != m_swap->Width() || (UINT)m_window.Height() != m_swap->Height()) m_swap->Resize(m_window.Width(), m_window.Height());

    const auto beginStart = std::chrono::steady_clock::now();
    m_device->BeginFrame();
    const UINT captureSlot=m_device->FrameIndex();
    // BeginFrame waited for this slot's fence, so its readback can be
    // mapped without globally idling the GPU or draining another slot.
    if(m_pendingCaptures[captureSlot].resource){
        WriteCapture(m_pendingCaptures[captureSlot]);
        m_pendingCaptures[captureSlot]={};
    }
    if (m_collectFrameStats)
        AddUiTiming("<begin frame>", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - beginStart).count());
    const auto uiStart = std::chrono::steady_clock::now();
    m_ctx.viewRequests.clear();
    m_ctx.projectPanelRect = {};
    m_imgui.NewFrame();
    BuildUi();
    if (m_collectFrameStats) {
        const auto renderStart = std::chrono::steady_clock::now();
        ImGui::Render();
        AddUiTiming("<imgui render>", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - renderStart).count());
    } else {
        ImGui::Render();
    }
    const auto uiEnd = std::chrono::steady_clock::now();

    ID3D12GraphicsCommandList* cmd = m_device->Cmd();
    using Graph=MyEngine::Grafika::KepkockaGraf;
    Graph graph;
    std::unordered_map<rhi::Texture*,Graph::Eroforras> imported;
    auto toRhiState=[](Graph::Allapot state){
        switch(state){
        case Graph::Allapot::Kozos:return rhi::ResourceState::Kozos;
        case Graph::Allapot::RenderCel:return rhi::ResourceState::RenderCel;
        case Graph::Allapot::MelysegIras:return rhi::ResourceState::MelysegIras;
        case Graph::Allapot::PixelShaderOlvasas:return rhi::ResourceState::PixelShaderOlvasas;
        case Graph::Allapot::ComputeShaderOlvasas:return rhi::ResourceState::ComputeShaderOlvasas;
        case Graph::Allapot::NemRaszterIras:return rhi::ResourceState::NemRaszterIras;
        case Graph::Allapot::MasolasiForras:return rhi::ResourceState::MasolasiForras;
        case Graph::Allapot::MasolasiCel:return rhi::ResourceState::MasolasiCel;
        case Graph::Allapot::Megjelenites:return rhi::ResourceState::Megjelenites;
        }
        throw std::invalid_argument("Unsupported render graph resource state");
    };
    auto importTexture=[&](rhi::Texture* texture,const std::string& name){
        if(auto it=imported.find(texture);it!=imported.end())return it->second;
        auto id=graph.Importal(name,[texture,cmd,&toRhiState](Graph::Allapot state){texture->Transition(cmd,toRhiState(state));});
        imported.emplace(texture,id);return id;
    };
    std::vector<Graph::Hasznalat> compositeReads;
    for (auto& r : m_ctx.viewRequests) {
        r.view.ddgi=m_ctx.ddgi;
        r.view.sunContactShadows=m_ctx.sunContactShadows;
        r.view.taaEnabled=m_ctx.taaEnabled;
        r.view.legacySunProjection=m_ctx.legacySunProjection;
        r.view.comparisonFreeze=m_ctx.comparisonFreeze;
        if(m_ctx.standaloneGame)r.view.ddgi=DDGIPreviewSettings{};
        r.view.physicalAtmosphere = m_ctx.physicalAtmosphere;
        r.view.atmosphereRayleigh=m_ctx.atmosphereRayleigh;
        r.view.atmosphereMie=m_ctx.atmosphereMie;
        r.view.atmosphereOzone=m_ctx.atmosphereOzone;
        r.view.atmosphereGround=m_ctx.atmosphereGround;
        r.view.sunElevationOverride = m_ctx.sunElevationOverride;
        r.view.renderTime = static_cast<float>(m_environmentAnimationSeconds);
        r.view.toneMapping = m_ctx.toneMapping;
        r.view.lines = &r.lines;
        r.view.selected = r.useSelection ? &m_ctx.selection.ids : nullptr;
        if(m_captureViewport){r.view.grid.enabled=false;r.view.lines=nullptr;r.view.selected=nullptr;}
        auto* request=&r;
        const auto color=importTexture(r.target->color.get(),"Nezet szin");
        const auto depth=importTexture(r.target->depth.get(),"Nezet melyseg");
        if(std::none_of(compositeReads.begin(),compositeReads.end(),[&](const Graph::Hasznalat& h){return h.eroforras==color;}))
            compositeReads.push_back({color,Graph::Hozzaferes::Olvas,Graph::Allapot::PixelShaderOlvasas});
        graph.MenetetHozzaad("Nezet "+std::to_string(r.target->id),
            {{color,Graph::Hozzaferes::Iras,Graph::Allapot::RenderCel},{depth,Graph::Hozzaferes::Iras,Graph::Allapot::MelysegIras}},
            [this,request]{
                m_renderer->Render(request->scene ? *request->scene : *m_ctx.scene, request->view, *request->target);
                if(request->gameView)m_ctx.RecordGameFrame();
            });
    }
    const auto back=graph.Importal("Kepcsere",[this,cmd,&toRhiState](Graph::Allapot state){m_swap->Transition(cmd,toRhiState(state));});
    compositeReads.push_back({back,Graph::Hozzaferes::Iras,Graph::Allapot::RenderCel});
    graph.MenetetHozzaad("Felhasznaloi felulet kompozit",std::move(compositeReads),[&]{
    m_swap->TransitionToRenderTarget(cmd);
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = m_swap->BackBufferRtv();
    const float clear[4] = {0.09f, 0.09f, 0.10f, 1.0f};
    cmd->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    cmd->ClearRenderTargetView(rtv, clear, 0, nullptr);
    D3D12_VIEWPORT vp{0, 0, (float)m_swap->Width(), (float)m_swap->Height(), 0.0f, 1.0f}; D3D12_RECT sr{0, 0, (LONG)m_swap->Width(), (LONG)m_swap->Height()};
    cmd->RSSetViewports(1, &vp); cmd->RSSetScissorRects(1, &sr);
    ID3D12DescriptorHeap* heaps[] = {m_device->Srv().Heap()};
    cmd->SetDescriptorHeaps(1,heaps);
    m_imgui.RenderDrawData(cmd);
    });
    UINT graphTiming=0;
    graph.Futtat([&](const std::string& name,bool begin){
        if(begin)graphTiming=m_device->BeginGpuPass(name);
        else m_device->EndGpuPass(graphTiming);
    });
    Microsoft::WRL::ComPtr<ID3D12Resource> readback;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
    if (!capture.empty()) {
        rhi::Texture* captureTexture=nullptr;
        if(m_captureViewport){
            for(auto& request:m_ctx.viewRequests){
                if(request.target&&request.target->id==0&&request.target->color){
                    captureTexture=request.target->color.get();break;
                }
            }
            if(!captureTexture)throw std::runtime_error("No scene viewport available for capture");
            if(captureTexture->Format()!=DXGI_FORMAT_R8G8B8A8_UNORM)throw std::runtime_error("Unexpected viewport capture format");
        }
        auto* captureResource = captureTexture?captureTexture->Resource():m_swap->BackBuffer();
        const auto backDesc = captureResource->GetDesc();
        UINT64 bytes=0;
        m_device->Get()->GetCopyableFootprints(&backDesc,0,1,0,&layout,nullptr,nullptr,&bytes);
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type=D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC buffer{};
        buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width=bytes;
        buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;
        buffer.SampleDesc.Count=1;
        buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        SZ_HR(m_device->Get()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
        const auto previousState=captureTexture?captureTexture->State():D3D12_RESOURCE_STATE_PRESENT;
        if(captureTexture)captureTexture->Transition(cmd,D3D12_RESOURCE_STATE_COPY_SOURCE);
        else m_swap->Transition(cmd,D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION from{};
        from.pResource=captureResource;
        from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION to{};
        to.pResource=readback.Get();
        to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        to.PlacedFootprint=layout;
        cmd->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        if(captureTexture)captureTexture->Transition(cmd,previousState);
    }
    m_swap->TransitionToPresent(cmd);
    m_device->Submit();
    const auto submitEnd = std::chrono::steady_clock::now();
    m_swap->Present(m_vsync);
    const auto presentEnd = std::chrono::steady_clock::now();
    m_device->EndFrame();
    if(readback){
        PendingCapture pending{std::move(readback),layout,capture};
        if(m_asyncCapture)m_pendingCaptures[captureSlot]=std::move(pending);
        else {m_device->WaitIdle();WriteCapture(pending);}
    }
    UpdateWindowTitle();
    if (m_collectFrameStats) {
        const auto ms = [](auto from, auto to) { return std::chrono::duration<double, std::milli>(to - from).count(); };
        const double frameMs = m_lastFrameStart.time_since_epoch().count() ? ms(m_lastFrameStart, frameStart) : 0.0;
        m_lastFrameStart = frameStart;
        if(++m_benchmarkFrames>static_cast<u64>(m_warmupFrames)+rhi::kFramesInFlight)
            RecordFrameStats(frameMs, ms(uiStart, uiEnd), ms(uiEnd, submitEnd), ms(submitEnd, presentEnd), m_device->GpuFrameMs());
    }
}

 void EditorApp::FlushCaptures() {
    if(!m_device)return;
    if(!m_asyncCapture)return;
    m_device->WaitIdle();
    for(auto& pending:m_pendingCaptures){
        if(pending.resource)WriteCapture(pending);
        pending={};
    }
}

void EditorApp::WriteCapture(const PendingCapture& pending) {
    auto* readback=pending.resource.Get();
    const auto& layout=pending.layout;
    const auto& capture=pending.path;
    const auto width=layout.Footprint.Width, height=layout.Footprint.Height;
    BITMAPFILEHEADER header{};
    BITMAPINFOHEADER info{};
    header.bfType=0x4D42;
    header.bfOffBits=sizeof(header)+sizeof(info);
    header.bfSize=header.bfOffBits+width*height*4;
    info.biSize=sizeof(info);
    info.biWidth=static_cast<LONG>(width);
    info.biHeight=-static_cast<LONG>(height);
    info.biPlanes=1;
    info.biBitCount=32;
    std::ofstream out(capture,std::ios::binary);
    out.write(reinterpret_cast<const char*>(&header),sizeof(header));
    out.write(reinterpret_cast<const char*>(&info),sizeof(info));
    std::vector<UINT32> row(width);
    void* data=nullptr;
    SZ_HR(readback->Map(0,nullptr,&data));
    for (UINT y=0;y<height;++y) {
        const auto* rgba=reinterpret_cast<const UINT32*>(static_cast<const char*>(data)+layout.Offset+y*layout.Footprint.RowPitch);
        for (UINT x=0;x<width;++x)
            row[x]=0xFF000000u|(rgba[x]&0x0000FF00u)|((rgba[x]&255u)<<16)|((rgba[x]>>16)&255u);
        out.write(reinterpret_cast<const char*>(row.data()),row.size()*4);
    }
    const D3D12_RANGE noWrite{0,0};
    readback->Unmap(0,&noWrite);
    if (!out) throw std::runtime_error("Editor capture write failed");
    Microsoft::WRL::ComPtr<ID3D12InfoQueue> queue;
    if (SUCCEEDED(m_device->Get()->QueryInterface(IID_PPV_ARGS(&queue)))) {
        unsigned errors=0;
        for (UINT64 i=0;i<queue->GetNumStoredMessages();++i) {
            SIZE_T n=0;
            if (FAILED(queue->GetMessage(i,nullptr,&n)) || !n) continue;
            std::vector<uint64_t> storage((n+7)/8);
            auto* msg=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
            if (SUCCEEDED(queue->GetMessage(i,msg,&n)) && msg->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) {
                SZ_ERROR("DX12 validation","{}",msg->pDescription);
                ++errors;
            }
        }
        SZ_INFO("DX12 validation","{} errors",errors);
        if (errors) m_captureFailed = true;
    }

}

void EditorApp::RecordFrameStats(double frameMs, double uiMs, double recordMs, double presentMs, double gpuMs) {
    constexpr size_t kMaxSamples = 30000;                  // ~2.5 minutes at 180 Hz
    if (m_statFrameMs.size() >= kMaxSamples) return;
    const auto sample=m_statFrameMs.size();
    for(const auto& pass:m_device->GpuPassTimings())m_passSamples.push_back({sample,pass.name,pass.ms});
    m_renderSamples.push_back(m_renderer->Stats());
    m_statFrameMs.push_back(static_cast<float>(frameMs));
    m_statUiMs.push_back(static_cast<float>(uiMs));
    m_statRecordMs.push_back(static_cast<float>(recordMs));
    m_statPresentMs.push_back(static_cast<float>(presentMs));
    m_statGpuMs.push_back(static_cast<float>(gpuMs));
}

void EditorApp::ReportFrameStats() {
    if (m_statFrameMs.empty()) return;
    const auto percentile = [](std::vector<float> v, double p) {
        std::sort(v.begin(), v.end());
        if (v.empty()) return 0.0f;
        const size_t index = std::min(v.size() - 1, static_cast<size_t>(p * (v.size() - 1)));
        return v[index];
    };
    const auto average = [](const std::vector<float>& v) {
        double sum = 0.0;
        for (float x : v) sum += x;
        return v.empty() ? 0.0 : sum / v.size();
    };
    std::vector<float> intervals;
    intervals.reserve(m_statFrameMs.size());
    for (float ms : m_statFrameMs) if (ms > 0.0f) intervals.push_back(ms);
    if (intervals.empty()) return;
    const float median = percentile(intervals, 0.5);
    size_t slowFrames = 0;
    for (float ms : intervals) if (ms > median * 1.5f) ++slowFrames;
    SZ_INFO("Perf", "Frame timing: {} frames | interval ms avg {:.2f} p50 {:.2f} p95 {:.2f} p99 {:.2f} max {:.2f}",
            intervals.size(), average(intervals), median, percentile(intervals, 0.95), percentile(intervals, 0.99),
            *std::max_element(intervals.begin(), intervals.end()));
    SZ_INFO("Perf", "CPU ms | UI build p50 {:.2f} p99 {:.2f} | record p50 {:.2f} p99 {:.2f} | present wait p50 {:.2f} p99 {:.2f} | GPU p50 {:.2f} p99 {:.2f}",
            percentile(m_statUiMs, 0.5), percentile(m_statUiMs, 0.99),
            percentile(m_statRecordMs, 0.5), percentile(m_statRecordMs, 0.99),
            percentile(m_statPresentMs, 0.5), percentile(m_statPresentMs, 0.99),
            percentile(m_statGpuMs, 0.5), percentile(m_statGpuMs, 0.99));
    SZ_INFO("Perf", "Slow frames (>1.5x median): {} ({:.2f}%)", slowFrames, 100.0 * double(slowFrames) / intervals.size());
    if (!m_panelMs.empty()) {
        std::string panels;
        for (const auto& [name, total] : m_panelMs)
            panels += std::format("{} {:.2f} ms | ", name, total / intervals.size());
        SZ_INFO("Perf", "UI panels (avg per frame): {}", panels);
    }

    const fs::path csv = m_frameStatsFile.empty()?GetUserDataDir()/"Logs"/"frametimes.csv":m_frameStatsFile;
    if(csv.has_parent_path())fs::create_directories(csv.parent_path());
    std::ofstream out(csv);
    out.imbue(std::locale::classic());
    if (!out) { SZ_WARN("Perf", "Could not write {}", PathToUtf8(csv)); return; }
    out << "frame,interval_ms,ui_ms,record_ms,present_ms,gpu_ms,candidates,visible,surface_draws,shadow_draws,triangles,ray_instances,cull_nodes,cull_tests,constant_bytes,active_lights,light_references,light_grid_full_scan\n";
    for (size_t i = 0; i < m_statFrameMs.size(); ++i)
        out << i << ',' << m_statFrameMs[i] << ',' << m_statUiMs[i] << ',' << m_statRecordMs[i] << ','
            << m_statPresentMs[i] << ',' << m_statGpuMs[i] << ','
            << m_renderSamples[i].candidates << ',' << m_renderSamples[i].visible << ',' << m_renderSamples[i].drawCalls << ','
            << m_renderSamples[i].shadowDraws << ',' << m_renderSamples[i].triangles << ',' << m_renderSamples[i].rayInstances << ','
            << m_renderSamples[i].cullingNodes << ',' << m_renderSamples[i].cullingTests << ',' << m_renderSamples[i].constantBytes << ',' << m_renderSamples[i].activeLights << ','
            << m_renderSamples[i].lightReferences << ',' << m_renderSamples[i].lightGridFullScan << '\n';
    auto passes=csv;passes.replace_extension(".passes.csv");
    std::ofstream passFile(passes);
    passFile.imbue(std::locale::classic());
    passFile << "sample,pass,gpu_ms\n";
    for(const auto& p:m_passSamples)passFile << p.frame << ',' << p.name << ',' << p.ms << '\n';
    if(!out||!passFile)throw std::runtime_error("Could not write renderer benchmark CSV");
    SZ_INFO("Perf", "Frame timing CSV: {}", PathToUtf8(csv));
}

void EditorApp::UpdateWindowTitle() {
    std::string t = "SzEngine Next - " + (m_ctx.hasProject ? m_ctx.project.name : std::string("(no project)")) + " - " +
                    (m_ctx.scenePath.empty() ? std::string("Untitled") : PathToUtf8(m_ctx.scenePath.stem())) + (m_ctx.undo.IsDirty() ? "*" : "");
    if (t != m_lastTitle) { m_window.SetTitle(Widen(t)); m_lastTitle = t; }
}

void EditorApp::BuildDefaultLayout(ImGuiID root) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::DockBuilderRemoveNode(root);
    ImGui::DockBuilderAddNode(root, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(root, vp->WorkSize);
    ImGuiID center = root, left, right, bottom, project, console;
    left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.17f, nullptr, &center);
    right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.25f, nullptr, &center);
    bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.30f, nullptr, &center);
    ImGui::DockBuilderDockWindow("Hierarchy", left);
    ImGui::DockBuilderDockWindow("Inspektor###Inspector", right);
    ImGui::DockBuilderDockWindow("Scene", center);
    ImGui::DockBuilderDockWindow("Game", center);
    ImGui::DockBuilderSplitNode(bottom, ImGuiDir_Right, 0.36f, &console, &project);
    ImGui::DockBuilderDockWindow("Console", console);
    ImGui::DockBuilderDockWindow("Project", project);
    ImGui::DockBuilderFinish(root);
    for (auto& p : m_panels) p->open = true;
}

void EditorApp::BuildUi() {
    const auto mark = [&](const char* name, auto&& body) {
        if (!m_collectFrameStats) { body(); return; }
        const auto start = std::chrono::steady_clock::now();
        body();
        AddUiTiming(name, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    };
    if (m_playerBuild) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape,false)) m_window.Quit();
        auto* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->Pos);
        ImGui::SetNextWindowSize(viewport->Size);
        mark("<scene view>", [&] { m_sceneView->OnGui(m_ctx); });
        return;
    }
    mark("<shortcuts>", [&] { Shortcuts(); });
    mark("<menu>", [&] { MainMenu(); });
    mark("<toolbar>", [&] { Toolbar(); });
    mark("<status>", [&] { StatusBar(); });
    ImGuiID dock = 0;
    mark("<dockspace>", [&] { dock = ImGui::DockSpaceOverViewport(ImGui::GetID("SzDockSpace"), ImGui::GetMainViewport(), ImGuiDockNodeFlags_None); });
    mark("<layout>", [&] {
        if (m_resetLayout || !m_hasSavedLayout) { BuildDefaultLayout(dock); m_resetLayout = false; m_hasSavedLayout = true; }
        m_ctx.selection.Prune(*m_ctx.scene);
    });
    for (auto& p : m_panels) {
        if (!p->open) continue;
        if (!m_collectFrameStats) { p->OnGui(m_ctx); continue; }
        const auto start = std::chrono::steady_clock::now();
        p->OnGui(m_ctx);
        AddUiTiming(p->Title(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    }
    if (m_projectPanel->ConsumeFocusRequest()) ImGui::SetWindowFocus("Project");
    mark("<modals>", [&] { Modals(); });
}

void EditorApp::AddUiTiming(const char* name, double ms) {
    if(m_benchmarkFrames<static_cast<u64>(m_warmupFrames)+rhi::kFramesInFlight)return;
    auto found = std::find_if(m_panelMs.begin(), m_panelMs.end(),
        [&](const auto& entry) { return entry.first == name; });
    if (found == m_panelMs.end()) m_panelMs.emplace_back(name, ms); else found->second += ms;
}

// ------------------------------------------------------------------ shortcuts, menus, toolbar
void EditorApp::DoUndo() { m_ctx.undo.Undo(); m_ctx.selection.Prune(*m_ctx.scene); }
void EditorApp::DoRedo() { m_ctx.undo.Redo(); m_ctx.selection.Prune(*m_ctx.scene); }

void EditorApp::Shortcuts() {
    ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput) return;
    const bool ctrl = io.KeyCtrl, shift = io.KeyShift;
    auto pressed = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, false); };
    if (pressed(ImGuiKey_F5)) {
        if (m_ctx.playState == PlayState::Stopped) m_sceneView->StartPlay(m_ctx);
        else m_sceneView->StopPlay(m_ctx);
    }
    if (pressed(ImGuiKey_F6) && m_ctx.playState != PlayState::Stopped) m_sceneView->TogglePause(m_ctx);
    if (ctrl && pressed(ImGuiKey_N)) Guard([this] { NewScene(); });
    if (ctrl && pressed(ImGuiKey_O)) Guard([this] { if (auto p = dialogs::OpenFile(m_window.Handle(), L"Open Scene", L"SzEngine scene (*.szscene)", L"*.szscene")) OpenSceneFile(*p); });
    if (ctrl && !shift && pressed(ImGuiKey_S)) SaveScene();
    if (ctrl && shift && pressed(ImGuiKey_S)) SaveSceneAs();
    if (ctrl && !shift && ImGui::IsKeyPressed(ImGuiKey_Z)) DoUndo();
    if ((ctrl && pressed(ImGuiKey_Y)) || (ctrl && shift && pressed(ImGuiKey_Z))) DoRedo();
    if (ctrl && pressed(ImGuiKey_D)) DuplicateSelection(m_ctx);
    if (ctrl && pressed(ImGuiKey_C)) CopySelection(m_ctx);
    if (ctrl && pressed(ImGuiKey_V)) PasteObjects(m_ctx, nullptr);
    if (ctrl && pressed(ImGuiKey_X)) { CopySelection(m_ctx); DeleteSelection(m_ctx); }
    if (ctrl && pressed(ImGuiKey_A)) SelectAll(m_ctx);
}

void EditorApp::MainMenu() {
    if (!ImGui::BeginMainMenuBar()) return;
    EditorContext& c = m_ctx;
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("New Project...")) Guard([this] { m_openNewProject = true; CopyToBuf(m_newProjectDir, sizeof(m_newProjectDir), PathToUtf8(fs::path(SZ_EDITOR_DEFAULT_PROJECT))); });
        if (ImGui::MenuItem("Open Project...")) Guard([this] { if (auto p = dialogs::PickFolder(m_window.Handle(), L"Open Project (folder with a .szproj)")) { if (!OpenProject(*p)) MessageBoxW(m_window.Handle(), L"Not a valid SzEngine project folder (see Console).", L"Open Project", MB_ICONWARNING); } });
        ImGui::Separator();
        if (ImGui::MenuItem("GTA VI Leonida Demo")) Guard([this] {
            NewScene();
            m_renderer->PopulateGTADemo(*m_ctx.scene);
            m_sceneView->UseGTACamera();
        });
        if (ImGui::MenuItem("BMW Daylight Demo")) Guard([this] {
            NewScene();
            m_renderer->PopulateBMW(*m_ctx.scene);
            m_sceneView->UseBMWCamera();
        });
        if (ImGui::MenuItem("BMW Sunset Reference",nullptr,false,c.hasProject)) Guard([this] {
            const auto path=m_ctx.assets.AbsPath("Assets/Scenes/BMW 2002 - Sunset Reference.szscene");
            if(OpenSceneFile(path))m_hierarchyPanel->ExpandBMWPartsOnce();
        });
        if (ImGui::MenuItem("BMW Palm Showcase Demo")) Guard([this] {
            const auto existing=m_ctx.assets.AbsPath("Assets/Scenes/BMW 2002 - Palm Showcase.szscene");
            if(fs::exists(existing)){if(OpenSceneFile(existing))m_hierarchyPanel->ExpandBMWPartsOnce();return;}
            NewScene();
            m_renderer->PopulateBMWPalmShowcase(*m_ctx.scene);
            m_sceneView->UsePalmShowcaseCamera();
            m_hierarchyPanel->ExpandBMWPartsOnce();
            m_ctx.scenePath = m_ctx.assets.AbsPath("Assets/Scenes/BMW 2002 - Palm Showcase.szscene");
            SaveScene();
        });
        if (ImGui::MenuItem("GI Window Room Demo", nullptr, false, c.hasProject)) Guard([this] {
            OpenSceneFile(m_ctx.assets.AbsPath("Assets/Scenes/GI Window Room.szscene"));
        });
        if (ImGui::MenuItem("Reflection Room Reference", nullptr, false, c.hasProject)) Guard([this] {
            OpenSceneFile(m_ctx.assets.AbsPath("Assets/Scenes/Reflection Room Reference.szscene"));
        });
        if (ImGui::MenuItem("Open Reflection Room Reference Photo", nullptr, false, c.hasProject)) Guard([this] {
            const auto directory = m_ctx.project.root / "References";
            const auto photo = directory / "Reflection Room Reference.jpg";
            if (!fs::is_regular_file(photo)) {
                SZ_ERROR("Editor", "Reflection room reference photo is missing: {}", PathToUtf8(photo));
                return;
            }
            const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(
                m_window.Handle(), L"open", photo.c_str(), nullptr, directory.c_str(), SW_SHOWNORMAL));
            if (result <= 32) SZ_ERROR("Editor", "Could not open the reflection room reference photo ({})", result);
        });
        if (ImGui::MenuItem("New Scene", "Ctrl+N")) Guard([this] { NewScene(); });
        if (ImGui::MenuItem("Open Scene...", "Ctrl+O", false, c.hasProject)) Guard([this] { if (auto p = dialogs::OpenFile(m_window.Handle(), L"Open Scene", L"SzEngine scene (*.szscene)", L"*.szscene")) OpenSceneFile(*p); });
        ImGui::Separator();
        if (ImGui::MenuItem("Save", "Ctrl+S")) SaveScene();
        if (ImGui::MenuItem("Save As...", "Ctrl+Shift+S")) SaveSceneAs();
        if (ImGui::MenuItem("Save Project", nullptr, false, c.hasProject)) { auto r = SaveProject(c.project); if (!r) SZ_ERROR("Project", "{}", r.error()); SaveScene(); }
        ImGui::Separator();
        if (ImGui::MenuItem("Build Windows...", nullptr, false, c.hasProject)) Defer([this]{ ExportWindows(false); });

        if (ImGui::MenuItem("Build and Run (Windows)...", nullptr, false, c.hasProject)) Defer([this]{ ExportWindows(true); });
        ImGui::Separator();
        if (ImGui::MenuItem("Exit", "Alt+F4")) Guard([this] { m_window.Quit(); });
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        std::string un = c.undo.CanUndo() ? "Undo " + c.undo.UndoName() : "Undo", rn = c.undo.CanRedo() ? "Redo " + c.undo.RedoName() : "Redo";
        if (ImGui::MenuItem(un.c_str(), "Ctrl+Z", false, c.undo.CanUndo())) DoUndo();
        if (ImGui::MenuItem(rn.c_str(), "Ctrl+Y", false, c.undo.CanRedo())) DoRedo();
        ImGui::Separator();
        bool has = !c.selection.ids.empty();
        if (ImGui::MenuItem("Cut", "Ctrl+X", false, has)) { CopySelection(c); DeleteSelection(c); }
        if (ImGui::MenuItem("Copy", "Ctrl+C", false, has)) CopySelection(c);
        if (ImGui::MenuItem("Paste", "Ctrl+V", false, c.hasObjectClipboard)) PasteObjects(c, nullptr);
        ImGui::Separator();
        if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, has)) DuplicateSelection(c);
        if (ImGui::MenuItem("Delete", "Del", false, has)) DeleteSelection(c);
        if (ImGui::MenuItem("Select All", "Ctrl+A")) SelectAll(c);
        ImGui::Separator();
        ImGui::MenuItem("Preferences... (phase F10)", nullptr, false, false);
        ImGui::MenuItem("Project Settings... (phase F10)", nullptr, false, false);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Assets")) {
        bool hp = c.hasProject;
        if (ImGui::BeginMenu("Create", hp)) {
            if (ImGui::MenuItem("Folder")) CreateAsset(false);
            if (ImGui::MenuItem("Scene")) CreateAsset(true);
            if (ImGui::MenuItem("Material", nullptr, false, hp)) {
                auto r = c.assets.CreateMaterial(c.currentFolder);
                if (!r) SZ_ERROR("Assets", "Create material failed: {}", r.error());
                else c.selectedAssetPath = r.value();
            }
            ImGui::MenuItem("Prefab (phase F2)", nullptr, false, false);
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Import New Asset...", nullptr, false, hp)) ImportViaDialog();
        ImGui::MenuItem("Import Package... (phase F8)", nullptr, false, false);
        if (ImGui::MenuItem("Refresh", nullptr, false, hp)) { std::vector<std::string> w; c.assets.Refresh(&w); for (auto& s : w) SZ_WARN("Assets", "{}", s); SZ_INFO("Assets", "Refreshed"); }
        ImGui::MenuItem("Reimport (phase F2: importers)", nullptr, false, false);
        ImGui::Separator();
        bool one = m_projectPanel->SelectedCount() == 1, any = m_projectPanel->SelectedCount() > 0;
        if (ImGui::MenuItem("Rename", "F2", false, one)) m_projectPanel->RenameSelected(c);
        ImGui::MenuItem("Move (drag & drop in the Project panel)", nullptr, false, false);
        if (ImGui::MenuItem("Duplicate", nullptr, false, any)) m_projectPanel->DuplicateSelected(c);
        if (ImGui::MenuItem("Delete", "Del", false, any)) m_projectPanel->DeleteSelected();
        if (ImGui::MenuItem("Show in Explorer", nullptr, false, hp)) m_projectPanel->ShowSelectedInExplorer(c);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("GameObject")) {
        DrawCreateObjectMenu(c, c.Active());
        ImGui::MenuItem("Audio (phase F7)", nullptr, false, false);
        ImGui::MenuItem("UI (later phase)", nullptr, false, false);
        ImGui::MenuItem("Effects (later phase)", nullptr, false, false);
        ImGui::MenuItem("Terrain (phase F9)", nullptr, false, false);
        ImGui::Separator();
        if (ImGui::MenuItem("Align With View", nullptr, false, !c.selection.ids.empty())) AlignSelectionWithView(c, m_sceneView->CameraWorld());
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Component")) {
        GameObject* a = c.Active();
        if (ImGui::BeginMenu("Add Component", a != nullptr)) {
            for (auto& t : c.registry.All()) {
                if (!t->addable) continue;
                bool has = false; for (auto& comp : a->components) has = has || comp->typeInfo == t.get();
                if (ImGui::MenuItem((t->category + " / " + t->name).c_str(), nullptr, false, !has)) AddComponentToObject(c, a, t->name);
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Remove Component", a && a->components.size() > 1)) {
            if (a) for (int i = 1; i < (int)a->components.size(); ++i) if (ImGui::MenuItem(a->components[i]->typeInfo->name.c_str())) { RemoveComponentFromObject(c, a, i); break; }
            ImGui::EndMenu();
        }
        ImGui::Separator();
        ImGui::MenuItem("Physics (phase F7)", nullptr, false, false);
        if (ImGui::BeginMenu("Rendering")) {
            for (auto& t : c.registry.All()) if (t->addable && t->category == "Rendering") { bool has = false; if (a) for (auto& comp : a->components) has = has || comp->typeInfo == t.get(); if (ImGui::MenuItem(t->name.c_str(), nullptr, false, a && !has)) AddComponentToObject(c, a, t->name); }
            ImGui::EndMenu();
        }
        ImGui::MenuItem("Audio (phase F7)", nullptr, false, false);
        ImGui::MenuItem("Animation (later phase)", nullptr, false, false);
        ImGui::MenuItem("Scripts (phase F7)", nullptr, false, false);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Rendering")) {
        ImGui::MenuItem("VSync (display refresh limit)",nullptr,&m_vsync);
        if(ImGui::BeginMenu("MSAA")){
            for(int n:{1,2,4,8}){std::string label=std::to_string(n)+"x";if(ImGui::MenuItem(label.c_str(),nullptr,c.nativeMsaa==n))c.nativeMsaa=n;}
            ImGui::EndMenu();
        }
        ImGui::MenuItem("Temporal anti-aliasing (TAA)",nullptr,&c.taaEnabled);
        ImGui::MenuItem("Sun shadows",nullptr,&c.nativeShadows);
        ImGui::MenuItem("DXR sun contact shadows (experimental)",nullptr,&c.sunContactShadows,c.nativeShadows);
        ImGui::MenuItem("GPU instancing",nullptr,&c.nativeInstancing);
        if(ImGui::BeginMenu("Global Illumination - Lumen-style GI")){
            auto& gi=c.ddgi;
            ImGui::TextWrapped("%s",m_renderer->DDGIStatus().c_str());
            for(const auto& pass:m_device->GpuPassTimings())
                if(pass.name.find("GI irradiance probes")!=std::string::npos||
                   pass.name.find("GI screen gather")!=std::string::npos)
                    ImGui::Text("%s: %.3f ms",pass.name.c_str(),pass.ms);
            ImGui::Separator();
            ImGui::Checkbox("Override scene camera (preview)",&gi.overrideCamera);
            ImGui::TextDisabled("Off: Camera Inspector settings or scene defaults");
            ImGui::BeginDisabled(!gi.overrideCamera);
            ImGui::Checkbox("Enable dynamic GI",&gi.enabled);
            ImGui::SliderFloat("GI intensity",&gi.intensity,0.0f,4.0f,"%.2f");
            ImGui::SliderFloat("Probe spacing (m)",&gi.spacing,.25f,20.0f,"%.2f");
            ImGui::SliderFloat("Hysteresis",&gi.hysteresis,0.0f,.99f,"%.2f");
            const int rays[]={64,128,256,512};
            if(ImGui::BeginCombo("Rays per probe",std::to_string(gi.rays).c_str())){
                for(int n:rays)if(ImGui::Selectable(std::to_string(n).c_str(),gi.rays==n))gi.rays=n;
                ImGui::EndCombo();
            }
            ImGui::Checkbox("Probe relocation",&gi.relocation);
            ImGui::Checkbox("Probe classification",&gi.classification);
            ImGui::Text("Requested ray budget: %d",gi.enabled?2048*gi.rays:0);
            ImGui::EndDisabled();
            if(ImGui::Combo("Debug view",&gi.debug,"Lit\0GI only\0Irradiance\0Probe distance\0Probe proximity / state\0")){
                c.nativeMotionDebug=false;c.nativeGBufferDebug=0;
            }
            if(gi.debug!=0 && ImGui::Button("Return to Lit"))gi.debug=0;
            if(ImGui::Button("Reset GI history"))m_renderer->ResetDDGI();
            if(ImGui::Button("Reset preview settings")){gi=DDGIPreviewSettings{};m_renderer->ResetDDGI();}
            ImGui::EndMenu();
        }
        if(ImGui::BeginMenu("Surface debug")){
            if(ImGui::MenuItem("Lit",nullptr,!c.nativeMotionDebug&&c.nativeGBufferDebug==0&&c.ddgi.debug==0)){c.nativeMotionDebug=false;c.nativeGBufferDebug=0;c.ddgi.debug=0;}
            if(ImGui::MenuItem("Motion vectors",nullptr,c.nativeMotionDebug)){c.nativeMotionDebug=true;c.nativeGBufferDebug=0;c.ddgi.debug=0;}
            const char* modes[]={"Base color","Roughness","Metalness","World normal","Material AO","Log distance","Clear coat"};
            for(int i=0;i<7;++i)if(ImGui::MenuItem(modes[i],nullptr,c.nativeGBufferDebug==i+2)){c.nativeGBufferDebug=i+2;c.nativeMotionDebug=false;c.ddgi.debug=0;}
            ImGui::EndMenu();
        }
        if(ImGui::BeginMenu("GPU timings")){
            ImGui::Text("Completed GPU frame: %.3f ms",m_device->GpuFrameMs());
            const auto& counters=m_renderer->Stats();
            ImGui::Text("Camera visibility: %llu / %llu",static_cast<unsigned long long>(counters.visible),static_cast<unsigned long long>(counters.candidates));
            ImGui::Text("Shadow draws: %llu | DXR instances: %llu",static_cast<unsigned long long>(counters.shadowDraws),static_cast<unsigned long long>(counters.rayInstances));
            ImGui::Text("Draw constants: %.2f KiB",double(counters.constantBytes)/1024.0);
            ImGui::Text("Visible lights: %llu | Tile references: %llu",static_cast<unsigned long long>(counters.activeLights),static_cast<unsigned long long>(counters.lightReferences));
            if(counters.lightGridFullScan)ImGui::TextUnformatted("Light grid budget exceeded: full scan fallback");
            ImGui::Text("Cull nodes: %llu | object tests: %llu",static_cast<unsigned long long>(counters.cullingNodes),static_cast<unsigned long long>(counters.cullingTests));
            ImGui::Separator();
            for(const auto& pass:m_device->GpuPassTimings())ImGui::Text("%s: %.3f ms",pass.name.c_str(),pass.ms);
            ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::BeginMenu("Atmosphere")) {
            if(ImGui::MenuItem("Hillaire - Physical Sky",nullptr,c.physicalAtmosphere)) c.physicalAtmosphere=true;
            if(ImGui::MenuItem("Legacy / HDR environment",nullptr,!c.physicalAtmosphere)) c.physicalAtmosphere=false;
            ImGui::Separator();
            bool animateSun=c.animateSun;
            if(ImGui::Checkbox("Animate sun and daylight",&animateSun)) {
                c.animateSun=animateSun;
                if(animateSun) m_sunAnimationSeconds=0.0;
                else c.sunElevationOverride=-999.0f;
            }
            if(c.animateSun)
                ImGui::SliderFloat("Day length (minutes)",&c.sunCycleMinutes,2.0f,60.0f,"%.0f");
            else {
                bool overrideSun=c.sunElevationOverride>=-90.0f;
                if(ImGui::Checkbox("Preview sun elevation",&overrideSun))
                    c.sunElevationOverride=overrideSun ? 15.0f : -999.0f;
                if(overrideSun) ImGui::SliderFloat("Elevation (deg)",&c.sunElevationOverride,-18.0f,90.0f,"%.1f");
                ImGui::TextDisabled("Off = scene Directional Light");
            }
            ImGui::Checkbox("Animate procedural clouds",&c.animateClouds);
            ImGui::Separator();
            ImGui::SliderFloat("Rayleigh",&c.atmosphereRayleigh,0.0f,4.0f,"%.2f");
            ImGui::SliderFloat("Mie / aerosols",&c.atmosphereMie,0.0f,8.0f,"%.2f");
            ImGui::SliderFloat("Ozone",&c.atmosphereOzone,0.0f,4.0f,"%.2f");
            ImGui::SliderFloat("Ground albedo",&c.atmosphereGround,0.0f,0.9f,"%.2f");
            if(ImGui::MenuItem("Reset Earth atmosphere")){
                c.atmosphereRayleigh=c.atmosphereMie=c.atmosphereOzone=1.0f;
                c.atmosphereGround=0.18f;
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Tone Mapping")) {
            const char* modes[] = {"Legacy Filmic", "AgX Neutral", "AgX Punchy", "AgX Golden"};
            for (int i=0;i<4;++i)
                if (ImGui::MenuItem(modes[i],nullptr,c.toneMapping==i)) c.toneMapping=i;
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Window")) {
        if (ImGui::BeginMenu("General")) { for (auto& p : m_panels) ImGui::MenuItem(p->Title(), nullptr, &p->open); ImGui::EndMenu(); }
        ImGui::MenuItem("Rendering (phase F3+)", nullptr, false, false);
        ImGui::MenuItem("Animation (later phase)", nullptr, false, false);
        ImGui::MenuItem("Analysis / Profiler (phase F10)", nullptr, false, false);
        ImGui::MenuItem("Package Manager (phase F8)", nullptr, false, false);
        ImGui::Separator();
        if (ImGui::BeginMenu("Layouts")) {
            if (ImGui::MenuItem("Default (reset)")) m_resetLayout = true;
            ImGui::Separator();
            for (auto& n : ListLayouts()) if (ImGui::MenuItem(n.c_str())) m_pendingLayoutLoad = n;
            ImGui::Separator();
            if (ImGui::MenuItem("Save Layout...")) m_openSaveLayout = true;
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("GTA VI")) {
        if (ImGui::MenuItem("Open GTA VI Leonida Demo")) Guard([this] {
            NewScene();
            m_renderer->PopulateGTADemo(*m_ctx.scene);
            m_sceneView->UseGTACamera();
        });
        ImGui::Separator();
        if (auto* app = m_renderer ? m_renderer->NativeApp() : nullptr) {
            bool ocean = app->IsOceanEnabled();
            if (ImGui::MenuItem("Ocean (Gerstner Waves)", nullptr, &ocean)) app->SetOceanEnabled(ocean);
            bool terrain = app->IsTerrainEnabled();
            if (ImGui::MenuItem("Terrain (Tessellated)", nullptr, &terrain)) app->SetTerrainEnabled(terrain);
            bool city = app->IsCityEnabled();
            if (ImGui::MenuItem("City (Miami Block + Neon)", nullptr, &city)) app->SetCityEnabled(city);
            bool veg = app->IsVegetationEnabled();
            if (ImGui::MenuItem("Vegetation (Palms + Grass)", nullptr, &veg)) app->SetVegetationEnabled(veg);
            bool part = app->IsParticlesEnabled();
            if (ImGui::MenuItem("Particles (Rain / Sparks)", nullptr, &part)) app->SetParticlesEnabled(part);
            bool ssao = app->IsSSAOEnabled();
            if (ImGui::MenuItem("SSAO (HBAO+)", nullptr, &ssao)) app->SetSSAOEnabled(ssao);
            bool head = app->IsHeadlightsEnabled();
            if (ImGui::MenuItem("Car Headlights", nullptr, &head)) app->SetHeadlightsEnabled(head);
            ImGui::Separator();
            if (ImGui::BeginMenu("Time of Day")) {
                if (ImGui::MenuItem("Morning"))   app->ApplyTimePreset(0);
                if (ImGui::MenuItem("Noon"))      app->ApplyTimePreset(1);
                if (ImGui::MenuItem("Afternoon")) app->ApplyTimePreset(2);
                if (ImGui::MenuItem("Sunset"))    app->ApplyTimePreset(3);
                if (ImGui::MenuItem("Night"))     app->ApplyTimePreset(4);
                ImGui::EndMenu();
            }
        } else {
            ImGui::MenuItem("Load a native scene first...", nullptr, false, false);
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) {
        fs::path doc = GetExecutableDir() / "docs" / "README.md";
        std::error_code ec;
        if (ImGui::MenuItem("Documentation", nullptr, false, fs::exists(doc, ec))) OpenWithShell(doc);
        if (ImGui::MenuItem("About SzEngine")) m_openAbout = true;
        if (ImGui::MenuItem("Debug Information")) m_openDebugInfo = true;
        if (ImGui::MenuItem("Open Log File")) OpenWithShell(PathFromUtf8(m_logFile));
        ImGui::MenuItem("Report Issue (no tracker configured)", nullptr, false, false);
        ImGui::EndMenu();
    }
    ImGui::EndMainMenuBar();
}

void EditorApp::Toolbar() {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    float h = ImGui::GetFrameHeight() + 10.0f, b = ImGui::GetFrameHeight() + 2.0f;
    if (!ImGui::BeginViewportSideBar("##Toolbar", vp, ImGuiDir_Up, h, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings)) return;
    ImGui::SetCursorPos(ImVec2(8, 4));
    EditorContext& c = m_ctx;
    if (IconButton("view", Icon::Hand, b, c.tool == GizmoTool::View, "View tool (Q)")) c.tool = GizmoTool::View;
    ImGui::SameLine(0, 2); if (IconButton("move", Icon::Move, b, c.tool == GizmoTool::Move, "Move (W)")) c.tool = GizmoTool::Move;
    ImGui::SameLine(0, 2); if (IconButton("rot", Icon::Rotate, b, c.tool == GizmoTool::Rotate, "Rotate (E)")) c.tool = GizmoTool::Rotate;
    ImGui::SameLine(0, 2); if (IconButton("scale", Icon::Scale, b, c.tool == GizmoTool::Scale, "Scale (R)")) c.tool = GizmoTool::Scale;
    ImGui::SameLine(0, 14); if (ImGui::Button(c.localSpace ? "Local" : "Global", ImVec2(b * 2, b))) c.localSpace = !c.localSpace;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Gizmo coordinate space (scale always uses local axes)");
    ImGui::SameLine(0, 6); ImGui::Checkbox("Snap", &c.snapEnabled);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Move 1 unit, rotate 15 deg, scale 0.1. Hold Ctrl to invert.");
    ImGui::SameLine();
    float cx = (ImGui::GetWindowWidth() - 3 * b - 8) * 0.5f;
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), cx));
    const bool running = c.playState != PlayState::Stopped;
    if (IconButton("play", running ? Icon::Stop : Icon::Play, b, running, running ? "Stop (F5)" : "Play (F5)")) {
        if (running) m_sceneView->StopPlay(c); else m_sceneView->StartPlay(c);
    }
    ImGui::SameLine(0, 2);
    const bool paused = c.playState == PlayState::Paused;
    if (IconButton("pause", paused ? Icon::Play : Icon::Pause, b, paused, paused ? "Resume (F6)" : "Pause (F6)", running)) m_sceneView->TogglePause(c);
    ImGui::SameLine(0, 2);
    IconButton("step", Icon::Step, b, false, "Single-step requires scene simulation", false);
    ImGui::End();
}

void EditorApp::StatusBar() {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    float h = ImGui::GetFrameHeight() + 4.0f;
    if (!ImGui::BeginViewportSideBar("##Status", vp, ImGuiDir_Down, h, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings)) return;
    Logger& log = Logger::Get();
    if (log.Revision() != m_statusRevision) {
        m_statusRevision = log.Revision(); auto snap = log.Snapshot(); m_lastStatus.clear();
        for (size_t i = snap.size(); i-- > 0;) if (snap[i].level != LogLevel::Trace) { m_lastStatus = snap[i].message; break; }
    }
    ImGui::SetCursorPos(ImVec2(8, 2));
    ImGui::TextUnformatted(m_lastStatus.empty() ? "Ready" : m_lastStatus.c_str());
    char right[256];
    std::snprintf(right,sizeof right,"Objects %zu | Visible %llu | Draws %llu | GPU %.2f ms | %.0f FPS | %s",
        m_ctx.scene->Count(),static_cast<unsigned long long>(m_renderer->Stats().visible),
        static_cast<unsigned long long>(m_renderer->Stats().drawCalls),m_device->GpuFrameMs(),
        ImGui::GetIO().Framerate,m_vsync?"VSync ON":"VSync OFF");
    ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::CalcTextSize(right).x - 12);
    ImGui::TextDisabled("%s", right);
    ImGui::End();
}

// ------------------------------------------------------------------ modals
void EditorApp::Modals() {
    if (m_openUnsaved) { ImGui::OpenPopup("Unsaved changes"); m_openUnsaved = false; }
    if (m_openAbout) { ImGui::OpenPopup("About SzEngine"); m_openAbout = false; }
    if (m_openDebugInfo) { ImGui::OpenPopup("Debug Information"); m_openDebugInfo = false; }
    if (m_openNewProject) { ImGui::OpenPopup("New Project"); m_openNewProject = false; }
    if (m_openSaveLayout) { ImGui::OpenPopup("Save Layout"); m_openSaveLayout = false; }
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Unsaved changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("The scene '%s' has unsaved changes.", m_ctx.scenePath.empty() ? "Untitled" : PathToUtf8(m_ctx.scenePath.stem()).c_str());
        if (ImGui::Button("Save", ImVec2(110, 0))) { if (SaveScene()) { auto a = std::move(m_pendingAction); m_pendingAction = nullptr; ImGui::CloseCurrentPopup(); if (a) Defer(a); } }
        ImGui::SameLine(); if (ImGui::Button("Don't Save", ImVec2(110, 0))) { m_ctx.undo.MarkSaved(); auto a = std::move(m_pendingAction); m_pendingAction = nullptr; ImGui::CloseCurrentPopup(); if (a) Defer(a); }
        ImGui::SameLine(); if (ImGui::Button("Cancel", ImVec2(110, 0))) { m_pendingAction = nullptr; ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("About SzEngine", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("SzEngine Next  -  editor v%s (phases F0 + F1)", kEngineVersion);
        ImGui::TextDisabled("Original engine code. Dear ImGui (MIT) and D3D12 Memory Allocator (MIT) are used as libraries.");
        ImGui::TextDisabled("Rendering and assets beyond the F1 scope are not implemented yet - see docs/STATUS.md.");
        if (ImGui::Button("Close", ImVec2(110, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Debug Information", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        const rhi::AdapterInfo& a = m_device->Info();
        ImGui::Text("GPU: %s", a.name.c_str());
        ImGui::Text("Dedicated VRAM: %llu MB   Vendor id: 0x%04X", (unsigned long long)(a.dedicatedVideoMemory >> 20), a.vendorId);
        ImGui::Text("Max shader model: %s   In use: %s", a.maxShaderModel.c_str(), m_shaderModelInUse.c_str());
        ImGui::Text("Ray tracing tier: %d   Mesh shader tier: %d   Tearing: %s   Debug layer: %s", a.raytracingTier, a.meshShaderTier, a.allowTearing ? "yes" : "no", a.debugLayer ? "on" : "off");
        ImGui::Text("Dear ImGui %s   Frame %llu   Descriptors in use (SRV): %u", IMGUI_VERSION, (unsigned long long)m_device->FrameCount(), m_device->Srv().InUse());
        ImGui::Text("Project: %s", m_ctx.hasProject ? PathToUtf8(m_ctx.project.root).c_str() : "-");
        ImGui::Text("Scene: %zu objects, undo steps available: %s", m_ctx.scene->Count(), m_ctx.undo.CanUndo() ? "yes" : "no");
        ImGui::Text("Log: %s", m_logFile.c_str());
        if (ImGui::Button("Copy", ImVec2(110, 0))) ImGui::SetClipboardText(("GPU " + a.name + ", SM " + a.maxShaderModel + ", ImGui " + IMGUI_VERSION).c_str());
        ImGui::SameLine(); if (ImGui::Button("Close", ImVec2(110, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("New Project", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText("Name", m_newProjectName, sizeof(m_newProjectName));
        ImGui::InputText("Location", m_newProjectDir, sizeof(m_newProjectDir));
        ImGui::SameLine(); if (ImGui::Button("Browse...")) if (auto p = dialogs::PickFolder(m_window.Handle(), L"Project location")) CopyToBuf(m_newProjectDir, sizeof(m_newProjectDir), PathToUtf8(*p));
        ImGui::TextDisabled("The project is created in <Location>/<Name>.");
        if (ImGui::Button("Create", ImVec2(110, 0))) {
            std::string name = m_newProjectName; fs::path parent = PathFromUtf8(m_newProjectDir);
            ImGui::CloseCurrentPopup();
            Defer([this, parent, name] { if (!CreateNewProject(parent, name)) MessageBoxW(m_window.Handle(), L"Could not create the project (see Console).", L"New Project", MB_ICONWARNING); });
        }
        ImGui::SameLine(); if (ImGui::Button("Cancel", ImVec2(110, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Save Layout", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText("Name", m_layoutName, sizeof(m_layoutName));
        if (ImGui::Button("Save", ImVec2(110, 0))) { SaveLayoutAs(m_layoutName); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine(); if (ImGui::Button("Cancel", ImVec2(110, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

// ------------------------------------------------------------------ scene / project actions
void EditorApp::ExportWindows(bool launch) {
    auto parent = dialogs::PickFolder(m_window.Handle(), L"Windows build output folder");
    if (parent) (void)ExportWindowsTo(*parent, launch);
}

bool EditorApp::ExportWindowsTo(const fs::path& parent, bool launch) {
    std::string gameName = m_ctx.project.name;
    for (char& ch : gameName)
        if (!(ch >= 'a' && ch <= 'z') && !(ch >= 'A' && ch <= 'Z') && !(ch >= '0' && ch <= '9')) ch = '_';
    if (gameName.empty()) gameName = "SzGame";
    const auto executableName = PathFromUtf8(gameName + ".exe");
    const auto target = parent / PathFromUtf8(gameName + "_Windows");
    const auto staging = target/"PackageStaging";
    bool createdOutput = false;
    try {
        fs::create_directories(parent);
        const auto relative = fs::weakly_canonical(target).lexically_relative(fs::weakly_canonical(m_ctx.project.root/"Assets"));
        if (!relative.empty() && *relative.begin() != "..")
            throw std::runtime_error("Choose a build folder outside the project Assets folder.");
        if (!fs::create_directory(target)) throw std::runtime_error("Build folder already exists. Choose another output folder.");
        createdOutput = true;
        const auto bin = GetExecutableDir();
        const auto source = fs::path(SZ_EDITOR_ENGINE_ROOT);
        const auto copy = [&](const fs::path& from,const fs::path& to) {
            const auto output = to.extension()==".exe" || to=="dxcompiler.dll" || to=="dxil.dll" ? target : staging;
            fs::copy(from,output/to,fs::copy_options::recursive);
        };
        wchar_t executable[MAX_PATH]{};
        DWORD length = GetModuleFileNameW(nullptr, executable, MAX_PATH);
        if (!length || length == MAX_PATH) throw std::runtime_error("Could not locate Windows player executable");
        copy(executable,executableName);
        fs::create_directories(staging/"SzData");
        copy(bin/"dxcompiler.dll","dxcompiler.dll");
        copy(bin/"dxil.dll","dxil.dll");
        copy(bin/"Shaders","Shaders");
        copy(source/"shaders","SzData/Shaders");
        fs::create_directory(staging/"SzData/Renderer");
        copy(source/"assets"/"BMWSunset","SzData/Renderer/BMWSunset");
        copy(source/"assets"/"Materials","SzData/Renderer/Materials");
        const auto assetsRoot = fs::weakly_canonical(m_ctx.project.root/"Assets");
        const auto assetDestination = [&](const fs::path& original) -> fs::path {
            const auto checked = fs::weakly_canonical(original).lexically_relative(assetsRoot);
            if (checked.empty() || *checked.begin() == ".." || checked.has_root_path()) return {};
            return fs::path("SzData/Assets") / original.lexically_normal().lexically_relative(assetsRoot);
        };
        for (const auto& entry : fs::recursive_directory_iterator(assetsRoot)) {
            if (!entry.is_regular_file() || (entry.path().extension() != ".mat" && entry.path().extension() != ".szmesh")) continue;
            const auto destination = assetDestination(entry.path());
            if (destination.empty()) continue;
            fs::create_directories((staging/destination).parent_path());
            copy(entry.path(),destination);
            if (entry.path().extension() != ".mat") continue;
            MyEngine::MaterialAsset material;
            material.File=entry.path();
            if (!MyEngine::ReadMaterialAsset(material)) continue;
            for (const auto* ref : {&material.surfacePack, &material.albedoTexture, &material.normalTexture,
                 &material.roughnessTexture, &material.metallicTexture, &material.occlusionTexture,
                 &material.coatNormalTexture, &material.detailNormalTexture, &material.detailAlbedoTexture}) {
                if (ref->empty()) continue;
                const fs::path relativeMap=PathFromUtf8(*ref);
                if (relativeMap.has_root_path()) continue;
                const fs::path sourceMap=(entry.path().parent_path()/relativeMap).lexically_normal();
                const auto extension = ToLowerAscii(PathToUtf8(sourceMap.extension()));
                if (extension != ".png" && extension != ".jpg" && extension != ".jpeg" && extension != ".tif" &&
                    extension != ".tiff" && extension != ".bmp" && extension != ".dds" && extension != ".bgra") continue;
                const fs::path destMap=assetDestination(sourceMap);
                if (destMap.empty() || !fs::is_regular_file(sourceMap) || fs::exists(staging/destMap)) continue;
                fs::create_directories((staging/destMap).parent_path());
                copy(sourceMap,destMap);
            }
        }
        if (fs::exists(m_ctx.project.root/"Library"/"Scripts")) {
            fs::create_directory(staging/"SzData/Modules");
            for (const auto& entry : fs::directory_iterator(m_ctx.project.root/"Library"/"Scripts"))
                if (entry.is_regular_file() && entry.path().extension()==".dll")
                    copy(entry.path(),fs::path("SzData/Modules")/entry.path().filename());
        }
        auto result = WriteGamePackage(*m_ctx.scene,staging/"SzData/Content.szpak");
        if (!result) throw std::runtime_error(result.error());
        const auto contentFolder = target / "SzContent";
        fs::create_directory(contentFolder);
        GameVault(staging,contentFolder / PathFromUtf8(gameName + ".szgame"),true);
        fs::remove_all(staging);
        SZ_INFO("Build","Windows game created at {}",PathToUtf8(target));
        if (launch) {
            auto code = reinterpret_cast<INT_PTR>(ShellExecuteW(m_window.Handle(),L"open",(target/executableName).c_str(),nullptr,target.c_str(),SW_SHOWNORMAL));
            if (code <= 32) throw std::runtime_error("Could not launch Game.exe");
        }
        return true;
    } catch (const std::exception& e) {
        std::error_code ignored;
        if (createdOutput) fs::remove_all(staging,ignored);
        SZ_ERROR("Build","{}",e.what());
        return false;
    }
}

void EditorApp::Guard(std::function<void()> action) {
    if (!m_ctx.undo.IsDirty()) { Defer(std::move(action)); return; }
    m_pendingAction = std::move(action); m_openUnsaved = true;
}

void EditorApp::NewScene() {
    if(m_renderer)m_renderer->ResetTemporalHistory();
    if (m_ctx.playState != PlayState::Stopped && m_sceneView) m_sceneView->StopPlay(m_ctx);
    m_ctx.scene = std::make_unique<Scene>(&m_ctx.registry);
    if (m_ctx.animateSun) m_ctx.sunElevationOverride = -999.0f;
    m_ctx.animateSun = false;
    m_sunAnimationSeconds = 0.0;
    m_environmentAnimationSeconds = m_environmentTimeOffset;
    BuildDefaultScene(*m_ctx.scene); m_ctx.scene->name = "Untitled";
    m_ctx.scenePath.clear(); m_ctx.undo.Clear(); m_ctx.selection.Clear();
    SZ_INFO("Editor", "New scene");
}

bool EditorApp::OpenSceneFile(const fs::path& abs) {
    auto tmp = std::make_unique<Scene>(&m_ctx.registry);
    std::vector<std::string> warn;
    auto r = LoadSceneFile(*tmp, abs, &warn);
    if (!r) { SZ_ERROR("Editor", "Cannot open scene: {}", r.error()); return false; }         // the current scene stays untouched
    for (auto& w : warn) SZ_WARN("Editor", "{}: {}", PathToUtf8(abs.filename()), w);
    if (m_ctx.playState != PlayState::Stopped && m_sceneView) m_sceneView->StopPlay(m_ctx);
    if(m_renderer)m_renderer->ResetTemporalHistory();
    m_ctx.scene = std::move(tmp); m_ctx.scenePath = abs;
    const bool wasAnimatingSun=m_ctx.animateSun;
    m_ctx.animateSun = m_forceSunAnimation;
    m_sunAnimationSeconds = 0.0;
    m_lastSunAnimationTick = {};
    m_environmentAnimationSeconds = m_environmentTimeOffset;
    m_lastEnvironmentAnimationTick = {};
    if (wasAnimatingSun || m_ctx.animateSun) m_ctx.sunElevationOverride = -999.0f;
    if (m_sceneView && m_ctx.scene->name == "GTA VI - Leonida Demo") m_sceneView->UseGTACamera();
    else if (m_sceneView && m_ctx.scene->name == "GraphicsFeaturesDemo") m_sceneView->UseGraphicsCamera();
    else if (m_sceneView && m_ctx.scene->name == "BMW 2002 - Sunset Reference") m_sceneView->UseBMWSunsetReferenceCamera();
    else if (m_sceneView && m_ctx.scene->name == "BMW 2002 - Palm Showcase") m_sceneView->UsePalmShowcaseCamera();
    else if (m_sceneView && m_ctx.scene->name == "RTXGI DDGI Color Bounce") m_sceneView->UseGITestCamera();
    else if (m_sceneView && m_ctx.scene->name == "GI Window Room") m_sceneView->UseGIWindowRoomCamera();
    else if (m_sceneView && m_ctx.scene->name == "Reflection Room Reference") m_sceneView->UseReflectionRoomCamera();
    m_ctx.undo.Clear(); m_ctx.selection.Clear();
    SZ_INFO("Editor", "Opened scene '{}' ({} objects)", PathToUtf8(abs.filename()), m_ctx.scene->Count());
    return true;
}

bool EditorApp::SaveScene() {
    if (m_ctx.scenePath.empty()) return SaveSceneAs();
    auto r = SaveSceneFile(*m_ctx.scene, m_ctx.scenePath);
    if (!r) { SZ_ERROR("Editor", "Save failed: {}", r.error()); MessageBoxA(m_window.Handle(), r.error().c_str(), "Save failed", MB_ICONERROR); return false; }
    m_ctx.undo.MarkSaved();
    if (m_ctx.hasProject) m_ctx.assets.Refresh();
    SZ_INFO("Editor", "Saved {}", PathToUtf8(m_ctx.scenePath));
    return true;
}

bool EditorApp::SaveSceneAs() {
    fs::path dir = m_ctx.hasProject ? m_ctx.assets.AbsPath("Assets/Scenes") : fs::path();
    std::error_code ec; if (!dir.empty()) fs::create_directories(dir, ec);
    std::wstring def = m_ctx.scenePath.empty() ? L"New Scene.szscene" : m_ctx.scenePath.filename().wstring();
    auto p = dialogs::SaveFile(m_window.Handle(), L"Save Scene As", L"SzEngine scene (*.szscene)", L"*.szscene", L"szscene", def, dir);
    if (!p) return false;
    fs::path path = *p; if (path.extension() != ".szscene") path += ".szscene";
    m_ctx.scenePath = path; m_ctx.scene->name = PathToUtf8(path.stem());
    return SaveScene();
}

bool EditorApp::OpenProject(const fs::path& in) {
    auto p = LoadProject(in);
    if (!p) { SZ_ERROR("Project", "{}", p.error()); return false; }
    ProjectInfo project=p.value();
    std::error_code pathError;
    project.root=fs::absolute(project.root,pathError).lexically_normal();
    if (pathError) { SZ_ERROR("Project","Could not resolve project path: {}",pathError.message()); return false; }
    auto r = m_ctx.assets.Open(project.root);
    if (!r) { SZ_ERROR("Project", "{}", r.error()); return false; }
    std::vector<std::string> warn; m_ctx.assets.Refresh(&warn);
    for (auto& w : warn) SZ_WARN("Assets", "{}", w);
    m_renderer->SetProjectRoot(project.root);
    m_ctx.project = project; m_ctx.hasProject = true; m_ctx.currentFolder = "Assets";
    if (project.root == (fs::path(SZ_EDITOR_DEFAULT_PROJECT) / "My Project").lexically_normal())
        { SeedDefaultProjectAssets(project.root); m_ctx.assets.Refresh(); }
    m_lastProjectPath = PathToUtf8(m_ctx.project.root);
    bool loaded = false;
    for (auto* e : m_ctx.assets.Search(".szscene")) if (e->type == AssetType::Scene) { loaded = OpenSceneFile(m_ctx.assets.AbsPath(e->path)); break; }
    if (!loaded) NewScene();
    SZ_INFO("Project", "Opened project '{}' at {}", m_ctx.project.name, m_lastProjectPath);
    return true;
}

bool EditorApp::CreateNewProject(const fs::path& parent, const std::string& name) {
    fs::path dir = parent / PathFromUtf8(name);
    auto p = CreateProject(dir, name);
    if (!p) { SZ_ERROR("Project", "{}", p.error()); return false; }
    if (dir.lexically_normal() == (fs::path(SZ_EDITOR_DEFAULT_PROJECT) / "My Project").lexically_normal())
        SeedDefaultProjectAssets(dir);
    Scene tmp(&m_ctx.registry); BuildDefaultScene(tmp); tmp.name = "SampleScene";
    if (auto r = SaveSceneFile(tmp, dir / "Assets" / "Scenes" / "SampleScene.szscene"); !r) { SZ_ERROR("Project", "{}", r.error()); return false; }
    return OpenProject(dir);
}

void EditorApp::ImportViaDialog() {
    auto p = dialogs::OpenFile(m_window.Handle(), L"Import New Asset", L"All files (*.*)", L"*.*");
    if (!p) return;
    auto r = m_ctx.assets.Import(*p, m_ctx.currentFolder);
    if (r) SZ_INFO("Assets", "Imported -> {}", r.value()); else SZ_ERROR("Assets", "Import failed: {}", r.error());
}

void EditorApp::CreateAsset(bool scene) {
    if (!scene) { auto r = m_ctx.assets.CreateFolder(m_ctx.currentFolder, "New Folder"); if (!r) SZ_ERROR("Assets", "{}", r.error()); return; }
    Scene tmp(&m_ctx.registry); BuildDefaultScene(tmp); tmp.name = "New Scene";
    auto r = m_ctx.assets.CreateTextAsset(m_ctx.currentFolder, "New Scene", ".szscene", SceneToJson(tmp).Dump(2));
    if (!r) SZ_ERROR("Assets", "{}", r.error());
}

// ------------------------------------------------------------------ layouts / preferences
fs::path EditorApp::LayoutsDir() const { fs::path d = GetUserDataDir() / "Layouts"; std::error_code ec; fs::create_directories(d, ec); return d; }
std::vector<std::string> EditorApp::ListLayouts() const {
    std::vector<std::string> v; std::error_code ec;
    for (auto& e : fs::directory_iterator(LayoutsDir(), ec)) if (e.path().extension() == ".ini") v.push_back(PathToUtf8(e.path().stem()));
    std::sort(v.begin(), v.end());
    return v;
}
void EditorApp::SaveLayoutAs(const std::string& name) {
    if (name.empty() || name.find_first_of("<>:\"/\\|?*") != std::string::npos) { SZ_WARN("Editor", "Invalid layout name"); return; }
    if (m_imgui.SaveIni(LayoutsDir() / PathFromUtf8(name + ".ini"))) SZ_INFO("Editor", "Layout '{}' saved", name); else SZ_ERROR("Editor", "Could not save layout '{}'", name);
}
void EditorApp::LoadPrefs() {
    auto t = ReadTextFile(GetUserDataDir() / "editor_prefs.json");
    if (!t) return;
    auto j = Json::Parse(t.value());
    if (!j) { SZ_WARN("Editor", "editor_prefs.json is corrupt and was ignored: {}", j.error()); return; }
    m_lastProjectPath = j.value().Get("lastProject").AsString();
    if (j.value().Find("vsync")) m_vsync = j.value().Get("vsync").AsBool(true);
    m_ctx.toneMapping = std::clamp(j.value().Get("toneMapping").AsInt(1),0,3);
    m_ctx.physicalAtmosphere = j.value().Get("physicalAtmosphere").AsBool(true);
    m_ctx.atmosphereRayleigh=std::clamp(float(j.value().Get("atmosphereRayleigh").AsNumber(1.0)),0.0f,4.0f);
    m_ctx.atmosphereMie=std::clamp(float(j.value().Get("atmosphereMie").AsNumber(1.0)),0.0f,8.0f);
    m_ctx.atmosphereOzone=std::clamp(float(j.value().Get("atmosphereOzone").AsNumber(1.0)),0.0f,4.0f);
    m_ctx.atmosphereGround=std::clamp(float(j.value().Get("atmosphereGround").AsNumber(0.18)),0.0f,0.9f);
}
void EditorApp::SavePrefs() const {
    Json j = Json::MakeObject(); j.Set("lastProject", m_lastProjectPath); j.Set("vsync", m_vsync); j.Set("toneMapping", m_ctx.toneMapping); j.Set("physicalAtmosphere", m_ctx.physicalAtmosphere);
    j.Set("atmosphereRayleigh",m_ctx.atmosphereRayleigh);j.Set("atmosphereMie",m_ctx.atmosphereMie);
    j.Set("atmosphereOzone",m_ctx.atmosphereOzone);j.Set("atmosphereGround",m_ctx.atmosphereGround);
    WriteTextFileAtomic(GetUserDataDir() / "editor_prefs.json", j.Dump(2));
}
} // namespace sz::editor
