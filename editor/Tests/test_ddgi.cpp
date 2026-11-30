#include "TestFramework.h"
#include "SzScene/SceneCommands.h"
using namespace sz;
SZ_TEST(DDGI_CameraSettingsSurviveSceneRoundTrip) {
    ComponentRegistry registry;RegisterBuiltinComponents(registry);
    Scene source(&registry);auto* object=source.Create("GI Camera");
    auto* camera=static_cast<Camera*>(source.AddComponent(object,"Camera"));
    camera->ddgiEnabled=false;camera->ddgiSpacing=.75f;camera->ddgiIntensity=1.25f;
    camera->ddgiRays=256;camera->ddgiHysteresis=.88f;camera->ddgiRelocation=false;camera->ddgiClassification=false;
    Scene restored(&registry);std::vector<std::string> warnings;
    CHECK(SceneFromJson(restored,SceneToJson(source),&warnings).ok());CHECK(warnings.empty());
    auto* result=restored.Find(object->id)->Get<Camera>();CHECK(result);
    CHECK(!result->ddgiEnabled&&!result->ddgiRelocation&&!result->ddgiClassification);
    CHECK(result->ddgiRays==256);
    CHECK(result->ddgiSpacing==.75f&&result->ddgiIntensity==1.25f&&result->ddgiHysteresis==.88f);
}
SZ_TEST(DDGI_OldCameraScenesReceiveUsableDefaults) {
    ComponentRegistry registry;RegisterBuiltinComponents(registry);Scene scene(&registry);
    auto json=Json::Parse(R"({"format":"szscene","version":1,"objects":[{"id":1,"name":"Camera","components":[{"type":"Camera","props":{}}]}]})");
    CHECK(json.ok());std::vector<std::string> warnings;
    CHECK(SceneFromJson(scene,json.value(),&warnings).ok());
    auto* camera=scene.Find(1)->Get<Camera>();CHECK(camera);
    CHECK(camera->ddgiEnabled&&camera->ddgiRelocation&&camera->ddgiClassification);
    CHECK(camera->ddgiRays==128);
    CHECK(camera->ddgiSpacing==2&&camera->ddgiIntensity==1);
}
