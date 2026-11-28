#pragma once
struct SzVector3 { float x,y,z; };
struct SzFrame { SzVector3 position, rotation; float deltaTime; };
class AActor {
public:
    virtual ~AActor() = default;
    virtual void BeginPlay(SzFrame&) {}
    virtual void Tick(SzFrame&) {}
    virtual void EndPlay(SzFrame&) {}
};
#define SZ_ACTOR(T) extern "C" __declspec(dllexport) AActor* CreateActor(){ return new T; } \
    extern "C" __declspec(dllexport) void DestroyActor(AActor* actor){ delete actor; }
