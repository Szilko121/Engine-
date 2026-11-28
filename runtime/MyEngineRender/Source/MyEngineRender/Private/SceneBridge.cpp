#include "SceneBridge.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "GameFramework/Pawn.h"
#include "UObject/Package.h"
#include "UnrealClient.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/StaticMesh.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkyLight.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace {
FVector Vector(const float* value) { return FVector(value[0], value[1], value[2]); }
struct SceneObject {
    RenderEntity Previous{};
    TWeakObjectPtr<AActor> Actor;
    TWeakObjectPtr<UMaterialInstanceDynamic> Material;
    uint32 Kind = ~0u;
};
TWeakObjectPtr<UWorld> ActiveWorld;
TWeakObjectPtr<ACameraActor> CameraActor;
TArray<SceneObject> Objects;
bool ComparisonRequested = false;
bool PlayRequested = false;
TWeakObjectPtr<UWorld> TravellingFrom;
int RequestedMap = 0;
int LoadedMap = -1;
TWeakObjectPtr<USkyAtmosphereComponent> EditorAtmosphere;
TWeakObjectPtr<USkyLightComponent> EditorSkyLight;
TWeakObjectPtr<ULevelStreamingDynamic> ComparisonLevel;
}

extern "C" __declspec(dllexport) void MyEngine_SetPlaying(int active)
{
    PlayRequested = active != 0;
}

extern "C" __declspec(dllexport) void MyEngine_SetComparison(int active)
{
    RequestedMap = active;
    ComparisonRequested = active == 1;
}

extern "C" __declspec(dllexport) int MyEngine_UpdateScene(const RenderCamera* camera, const RenderEntity* entities, uint32 count)
{
    if (!GEngine || !camera || (count && !entities)) return -1;
    UWorld* world = nullptr;
    for (const FWorldContext& context : GEngine->GetWorldContexts())
        if (context.WorldType == EWorldType::Game && context.World()) { world = context.World(); break; }
    if (!world || !world->HasBegunPlay()) return 0;
    const bool playing = world->GetOutermost()->GetName() == TEXT("/Game/ThirdPerson/Lvl_ThirdPerson");
    if (playing != PlayRequested) {
        if (TravellingFrom.Get() != world) {
            TravellingFrom = world;
            UGameplayStatics::OpenLevel(world, PlayRequested ? FName(TEXT("/Game/ThirdPerson/Lvl_ThirdPerson")) : FName(TEXT("/Engine/Maps/Entry")), true,
                PlayRequested ? TEXT("game=/Game/ThirdPerson/Blueprints/BP_ThirdPersonGameMode.BP_ThirdPersonGameMode_C") : TEXT(""));
        }
        return 0;
    }
    TravellingFrom.Reset();
    static int32 playFrames = 0;
    if (playing) {
        auto* pc = world->GetFirstPlayerController();
        if (pc && pc->GetPawn() && ++playFrames == 120) {
            UE_LOG(LogTemp, Display, TEXT("MyEngine Play: %s possesses %s"), *pc->GetClass()->GetPathName(), *pc->GetPawn()->GetClass()->GetPathName());
            const FString path = FPlatformMisc::GetEnvironmentVariable(TEXT("MYENGINE_PLAY_CAPTURE"));
            if (!path.IsEmpty()) FScreenshotRequest::RequestScreenshot(path, false, false);
        }
        return 1;
    }
    playFrames = 0;
    if (ActiveWorld.Get() != world) {
        ActiveWorld = world;
        LoadedMap = -1;
        ComparisonLevel.Reset();
        Objects.Reset();
        CameraActor = world->SpawnActor<ACameraActor>();
        AActor* sky = world->SpawnActor<AActor>();
        auto* atmosphere = NewObject<USkyAtmosphereComponent>(sky);
        sky->SetRootComponent(atmosphere);
        atmosphere->RegisterComponent();
        auto* skylight = world->SpawnActor<ASkyLight>()->GetLightComponent();
        skylight->SetMobility(EComponentMobility::Movable);
        skylight->SetRealTimeCaptureEnabled(true);
        EditorSkyLight = skylight;
        EditorAtmosphere = atmosphere;
    }
    if (LoadedMap != RequestedMap && ComparisonLevel.IsValid()) {
        ComparisonLevel->SetShouldBeVisible(false);
        ComparisonLevel->SetShouldBeLoaded(false);
        ComparisonLevel->SetIsRequestingUnloadAndRemoval(true);
        ComparisonLevel.Reset();
    }
    if (LoadedMap != RequestedMap) {
        EditorSkyLight->SetVisibility(RequestedMap != 2);
        EditorAtmosphere->SetVisibility(RequestedMap != 2);
        if (RequestedMap) {
            bool success = false;
            const TCHAR* map = RequestedMap == 2 ? TEXT("/Engine/Maps/Templates/TimeOfDay_Default") : TEXT("/Game/LightingSky/LightingSkyDemo");
            ComparisonLevel = ULevelStreamingDynamic::LoadLevelInstance(world, map, FVector::ZeroVector, FRotator::ZeroRotator, success);
            if (!success) return -1;
        }
        LoadedMap = RequestedMap;
    }
    auto* actor = CameraActor.Get();
    if (!actor) return -1;
    actor->SetActorLocationAndRotation(Vector(camera->position), Vector(camera->forward).Rotation());
    auto* lens = actor->GetCameraComponent();
    auto& post = lens->PostProcessSettings;
    post.bOverride_AutoExposureMethod = ComparisonRequested;
    post.bOverride_AutoExposureApplyPhysicalCameraExposure = ComparisonRequested;
    post.bOverride_AutoExposureBias = ComparisonRequested;
    post.AutoExposureMethod = AEM_Manual;
    post.AutoExposureApplyPhysicalCameraExposure = false;
    post.AutoExposureBias = -7.0f;
    static const FString capturePath = FPlatformMisc::GetEnvironmentVariable(TEXT("MYENGINE_REFERENCE_CAPTURE"));
    static int32 settledFrames = 0;
    if (!capturePath.IsEmpty() && ComparisonLevel.IsValid() && ComparisonLevel->IsLevelVisible() && ++settledFrames == 120)
        FScreenshotRequest::RequestScreenshot(capturePath, false, false);
    lens->bConstrainAspectRatio = false;
    lens->SetProjectionMode(camera->orthoWidth > 0 ? ECameraProjectionMode::Orthographic : ECameraProjectionMode::Perspective);
    lens->SetFieldOfView(camera->horizontalFov);
    if (camera->orthoWidth > 0) lens->SetOrthoWidth(camera->orthoWidth);
    if (auto* pc = world->GetFirstPlayerController(); pc && pc->GetViewTarget() != actor) pc->SetViewTarget(actor);
    for (int32 i = count; i < Objects.Num(); ++i)
        if (Objects[i].Actor.IsValid()) Objects[i].Actor->Destroy();
    Objects.SetNum(count);
    bool hasAtmosphereSun = false;
    for (uint32 i = 0; i < count; ++i) {
        const RenderEntity& e = entities[i];
        SceneObject& slot = Objects[i];
        // Comparison maps supply their own lighting. In an editable scene,
        // the first visible directional light drives the atmospheric sun.
        const bool atmosphereSun = RequestedMap == 0 && !hasAtmosphereSun && e.kind == 2 && e.visible;
        hasAtmosphereSun |= atmosphereSun;
        if (auto* sun = Cast<ADirectionalLight>(slot.Actor.Get()))
            CastChecked<UDirectionalLightComponent>(sun->GetLightComponent())->SetAtmosphereSunLight(atmosphereSun);
        if (slot.Actor.IsValid() && FMemory::Memcmp(&slot.Previous, &e, sizeof(e)) == 0) continue;
        if (slot.Kind != e.kind || !slot.Actor.IsValid()) {
            if (slot.Actor.IsValid()) slot.Actor->Destroy();
            slot = {};
            slot.Kind = e.kind;
            if (e.kind == 2) {
                auto* light = world->SpawnActor<ADirectionalLight>();
                auto* component = CastChecked<UDirectionalLightComponent>(light->GetLightComponent());
                component->SetMobility(EComponentMobility::Movable);
                component->SetAtmosphereSunLight(atmosphereSun);
                slot.Actor = light;
            } else {
                auto* mesh = world->SpawnActor<AStaticMeshActor>();
                auto* component = mesh->GetStaticMeshComponent();
                component->SetMobility(EComponentMobility::Movable);
                component->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,
                    e.kind == 1 ? TEXT("/Engine/BasicShapes/Sphere.Sphere") : TEXT("/Engine/BasicShapes/Cube.Cube")));
                auto* material = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Materials/M_MyEngine.M_MyEngine"));
                slot.Material = component->CreateDynamicMaterialInstance(0, material);
                slot.Actor = mesh;
            }
        }
        slot.Previous = e;
        auto* object = slot.Actor.Get();
        if (!object) return -1;
        object->SetActorHiddenInGame(!e.visible);
        object->SetActorTransform(FTransform(FQuat(e.rotation[0],e.rotation[1],e.rotation[2],e.rotation[3]),
            Vector(e.position), Vector(e.scale)));
        FLinearColor color(e.color[0],e.color[1],e.color[2]);
        if (e.kind == 2) {
            auto* light = CastChecked<UDirectionalLightComponent>(CastChecked<ADirectionalLight>(object)->GetLightComponent());
            light->SetLightColor(color);
            light->SetIntensity(e.lightIntensity);
            light->SetLightSourceAngle(e.sourceAngle);
            light->SetVisibility(e.visible != 0);
        } else if (auto* mat = slot.Material.Get()) {
            mat->SetVectorParameterValue(TEXT("BaseColor"),color);
            mat->SetScalarParameterValue(TEXT("Roughness"),e.roughness);
            mat->SetScalarParameterValue(TEXT("Metallic"),e.metallic);
        }
    }
    return 1;
}
