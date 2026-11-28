#pragma once
#include "SzEditor/EditorContext.h"
#include "SzEditor/SzActor.h"
#include "SzCore/Log.h"
#include <metahost.h>
#include <wrl/client.h>
#pragma comment(lib,"mscoree.lib")
namespace sz::editor {
class ScriptSession {
    struct Instance {
        GameObject* object{};
        HMODULE module{};
        AActor* actor{};
        void (*destroy)(AActor*){};
        std::string name;
        bool failed{};
    };
    Microsoft::WRL::ComPtr<ICLRRuntimeHost> clr;
    std::vector<Instance> instances;
    fs::path assembly;
    bool ManagedReady() {
        if (clr) return true;
        Microsoft::WRL::ComPtr<ICLRMetaHost> meta;
        Microsoft::WRL::ComPtr<ICLRRuntimeInfo> info;
        if (FAILED(CLRCreateInstance(CLSID_CLRMetaHost,IID_PPV_ARGS(&meta))) ||
            FAILED(meta->GetRuntime(L"v4.0.30319",IID_PPV_ARGS(&info))) ||
            FAILED(info->GetInterface(CLSID_CLRRuntimeHost,IID_PPV_ARGS(&clr)))) return false;
        if (FAILED(clr->Start())) { clr.Reset(); return false; }
        return true;
    }
    void Invoke(Instance& i,int event,float dt) {
        auto& t=i.object->GetTransform();
        SzFrame f{{t.localPosition.x,t.localPosition.y,t.localPosition.z},{t.localEuler.x,t.localEuler.y,t.localEuler.z},dt};
        if (i.actor) {
            if(event==0) i.actor->BeginPlay(f);
            else if(event==1) i.actor->Tick(f);
            else i.actor->EndPlay(f);
        } else {
            auto args=std::wstring(event==0?L"Start":event==1?L"Update":L"Stop")+L"|"+std::to_wstring(i.object->id)+L"|"+
                std::to_wstring(reinterpret_cast<uintptr_t>(&f))+L"|"+PathFromUtf8(i.name).wstring();
            DWORD status=1;
            if (!ManagedReady() || FAILED(clr->ExecuteInDefaultAppDomain(assembly.c_str(),L"SzEngine.Host",L"Invoke",args.c_str(),&status)) || status) {
                if(!i.failed) SZ_ERROR("Scripts","Could not execute {} on {}",i.name,i.object->name);
                i.failed=true; return;
            }
        }
        t.localPosition={f.position.x,f.position.y,f.position.z};
        t.localEuler={f.rotation.x,f.rotation.y,f.rotation.z};
    }
public:
    std::unique_ptr<Scene> scene;
    void Start(EditorContext& c) {
        Stop();
        scene=std::make_unique<Scene>(&c.registry);
        if(!SceneFromJson(*scene,SceneToJson(*c.scene),nullptr)) {scene.reset(); return;}
        auto folder = c.standaloneGame ? c.project.root/"SzData"/"Modules" : c.project.root/"Library"/"Scripts";
        assembly=folder/"GameScripts.dll";
        scene->ForEach([&](GameObject& o){
            auto* script=o.Get<GameScript>();
            if(!script || !script->enabled || !o.ActiveInHierarchy() || script->className.empty()) return;
            Instance i; i.object=&o; i.name=script->className;
            if(script->native) {
                if(i.name.find_first_of("/\\:")!=std::string::npos) return;
                i.module=LoadLibraryW((folder/(i.name+".dll")).c_str());
                auto create=i.module?reinterpret_cast<AActor*(*)()>(GetProcAddress(i.module,"CreateActor")):nullptr;
                i.destroy=i.module?reinterpret_cast<void(*)(AActor*)>(GetProcAddress(i.module,"DestroyActor")):nullptr;
                if(!create || !i.destroy || !(i.actor=create())) {
                    SZ_ERROR("Scripts","Cannot load native actor {}",i.name);
                    if(i.module) FreeLibrary(i.module); return;
                }
            }
            instances.push_back(i);
            Invoke(instances.back(),0,0);
        });
    }
    void Tick(float dt) { for(auto& i:instances) if(!i.failed) Invoke(i,1,dt); }
    void Stop() {
        for(auto& i:instances) {
            Invoke(i,2,0);
            if(i.actor) i.destroy(i.actor);
            if(i.module) FreeLibrary(i.module);
        }
        instances.clear(); scene.reset();
    }
    ~ScriptSession(){ Stop(); }
};
}
