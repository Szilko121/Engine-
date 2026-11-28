#include "TestFramework.h"
#include "SzScene/SceneCommands.h"
using namespace sz;

namespace {
struct Fixture {
    ComponentRegistry reg; Scene scene;
    Fixture() : scene(&reg) { RegisterBuiltinComponents(reg); }
    GameObject* Cube(const char* n, GameObject* parent = nullptr) {
        auto* o = scene.Create(n, parent); scene.AddComponent(o, "MeshFilter"); scene.AddComponent(o, "MeshRenderer"); return o;
    }
};
std::string Dump(Scene& s) { return SceneToJson(s).Dump(2); }
}

SZ_TEST(Scene_HierarchyAndTransform) {
    Fixture f;
    auto* a = f.Cube("A"); auto* b = f.Cube("B", a);
    a->GetTransform().localPosition = {10, 0, 0}; a->GetTransform().localScale = {2, 2, 2};
    b->GetTransform().localPosition = {1, 0, 0};
    CHECK(NearlyEqual(b->GetTransform().WorldPosition(), {12, 0, 0}));
    CHECK(f.scene.SetParent(b, nullptr, -1, true));                   // keep world
    CHECK(NearlyEqual(b->GetTransform().WorldPosition(), {12, 0, 0}) && NearlyEqual(b->GetTransform().localScale, {2, 2, 2}));
    CHECK(f.scene.SetParent(b, a)); CHECK(!f.scene.SetParent(a, b));  // cycle refused
    CHECK(!f.scene.SetParent(a, a));
    CHECK(b->IsDescendantOf(a) && a->children.size() == 1 && f.scene.Roots().size() == 1);
    CHECK(f.scene.UniqueName("A", nullptr) == "A (1)" && f.scene.UniqueName("A (1)", nullptr) == "A (1)");
    CHECK(!f.scene.RemoveComponent(a, 0));                             // Transform protected
    CHECK(f.scene.AddComponent(a, "Transform") == nullptr && f.scene.AddComponent(a, "Nope") == nullptr);
    f.scene.Destroy(a); CHECK(f.scene.Count() == 0 && f.scene.Roots().empty());
}

SZ_TEST(Scene_SaveLoadRoundTrip) {
    Fixture f;
    auto* a = f.Cube("Wall \"ő\""); a->tag = "Player"; a->layer = 5; a->editorLocked = true;
    a->GetTransform().localPosition = {1.5f, -2.25f, 0.1f}; a->GetTransform().localEuler = {10, 20, 30};
    a->Get<MeshFilter>()->mesh = BuiltinMesh::Sphere; a->Get<MeshRenderer>()->baseColor = {0.1f, 0.2f, 0.3f, 1};
    auto* b = f.Cube("Child", a); b->active = false;
    auto* l = f.scene.Create("Sun"); auto* light = static_cast<Light*>(f.scene.AddComponent(l, "Light")); light->type = LightType::Spot; light->intensity = 3.5f;
    f.scene.name = "Test";
    fs::path file = fs::current_path() / ".sz_scene_rt.szscene";
    CHECK(SaveSceneFile(f.scene, file).ok());
    Fixture g; std::vector<std::string> warn;
    auto r = LoadSceneFile(g.scene, file, &warn);
    CHECK(r.ok()); CHECK(warn.empty());
    CHECK(Dump(g.scene) == Dump(f.scene));                              // byte-identical round trip
    CHECK(g.scene.Count() == 3 && g.scene.Roots().size() == 2);
    auto* a2 = g.scene.Find(a->id); CHECK(a2 && a2->name == "Wall \"ő\"" && a2->children.size() == 1 && a2->editorLocked && a2->layer == 5);
    CHECK(g.scene.Find(l->id)->Get<Light>()->type == LightType::Spot);
    fs::remove(file);
}

SZ_TEST(Scene_CorruptAndForwardCompat) {
    Fixture f; std::vector<std::string> warn;
    auto load = [&](const char* text) { Fixture g; auto j = Json::Parse(text); return j.ok() ? SceneFromJson(g.scene, j.value(), &warn) : Result<void>(Error{j.error()}); };
    CHECK(!load("{\"format\":\"other\",\"version\":1,\"objects\":[]}").ok());
    CHECK(!load("{\"format\":\"szscene\",\"version\":99,\"objects\":[]}").ok());                       // newer than supported
    CHECK(!load("{\"format\":\"szscene\",\"version\":1,\"objects\":[{\"name\":\"x\"}]}").ok());       // no id
    CHECK(!load("{\"format\":\"szscene\",\"version\":1,\"objects\":[{\"id\":1},{\"id\":1}]}").ok());  // duplicate id
    CHECK(!load("{\"format\":\"szscene\",\"version\":1,\"objects\":[{\"id\":1,\"parent\":7}]}").ok());// missing parent
    CHECK(!load("{\"format\":\"szscene\",\"version\":1,\"objects\":[{\"id\":1,\"parent\":2},{\"id\":2,\"parent\":1}]}").ok()); // cycle
    CHECK(!load("{\"format\":\"szscene\",\"version\":1").ok());                                       // truncated file
    warn.clear();
    auto ok = load("{\"format\":\"szscene\",\"version\":1,\"objects\":[{\"id\":4,\"name\":\"X\",\"components\":[{\"type\":\"Transform\",\"props\":{\"position\":[1,2,3],\"bogus\":1,\"scale\":\"bad\"}},{\"type\":\"Ghost\"}]}]}");
    CHECK(ok.ok()); CHECK(warn.size() == 3);                                                          // unknown prop, invalid value, unknown component: all reported
}

SZ_TEST(Undo_PropertiesFieldsAndMerge) {
    Fixture f; UndoStack undo; auto* o = f.Cube("O");
    const PropertyInfo* pos = f.reg.Find("Transform")->Find("position");
    undo.MarkSaved(); CHECK(!undo.IsDirty());
    for (int i = 1; i <= 5; ++i) {                                      // simulated drag: 5 edits -> 1 undo step
        Vec3 before = o->GetTransform().localPosition; Vec3 after{(float)i, 0, 0};
        pos->set(o->GetTransform(), after);
        undo.Push(MakeSetPropertiesCommand(f.scene, o->id, 0, {{"position", before, after}}, "Move"));
    }
    CHECK(undo.IsDirty()); undo.Undo(); CHECK(o->GetTransform().localPosition == Vec3{});
    CHECK(!undo.IsDirty()); undo.Redo(); CHECK(o->GetTransform().localPosition.x == 5.0f); CHECK(undo.IsDirty());
    undo.MarkSaved(); undo.Push(MakeSetPropertiesCommand(f.scene, o->id, 0, {{"position", PropValue(Vec3{5, 0, 0}), PropValue(Vec3{6, 0, 0})}}, "Move"));
    o->GetTransform().localPosition.x = 6; undo.Undo(); CHECK(o->GetTransform().localPosition.x == 5.0f);   // not merged into the saved step
    ApplyObjectField(*o, ObjectField::Name, std::string("N2"));
    undo.Push(MakeSetObjectFieldCommand(f.scene, o->id, ObjectField::Name, std::string("O"), std::string("N2")));
    undo.Undo(); CHECK(o->name == "O"); undo.Redo(); CHECK(o->name == "N2");
    undo.Undo(); undo.Undo(); undo.Undo(); undo.Undo(); CHECK(!undo.CanUndo() || o->GetTransform().localPosition == Vec3{});
}

SZ_TEST(Undo_CreateDeleteReparentComponents) {
    Fixture f; UndoStack undo;
    auto* a = f.Cube("A"); auto* b = f.Cube("B"); auto* c = f.Cube("C"); auto* kid = f.Cube("Kid", b);
    kid->GetTransform().localPosition = {1, 2, 3}; b->GetTransform().localPosition = {10, 0, 0};
    std::string original = Dump(f.scene);
    const u64 aid = a->id, bid = b->id, cid = c->id, kidid = kid->id;
    // delete B (with its child) and C
    auto roots = FilterTopLevel({b, c, kid});
    CHECK(roots.size() == 2);
    undo.Push(MakeDeleteCommand(f.scene, CaptureSnapshots(f.scene, roots), "Delete"));
    f.scene.Destroy(b); f.scene.Destroy(c);
    CHECK(f.scene.Count() == 1);
    undo.Undo(); CHECK(Dump(f.scene) == original);                      // exact restore incl. ids, order, children
    undo.Redo(); CHECK(f.scene.Count() == 1); undo.Undo(); CHECK(Dump(f.scene) == original);
    // create + undo
    auto* d = f.Cube("D"); undo.Push(MakeCreateCommand(f.scene, CaptureSnapshots(f.scene, {d}), "Create"));
    std::string withD = Dump(f.scene); undo.Undo(); CHECK(Dump(f.scene) == original); undo.Redo(); CHECK(Dump(f.scene) == withD);
    undo.Undo();
    a = f.scene.Find(aid); b = f.scene.Find(bid); c = f.scene.Find(cid); kid = f.scene.Find(kidid);   // restored objects are new instances
    CHECK(a && b && c && kid);
    // reparent A and C under B at index 0, keep world
    Vec3 wa = a->GetTransform().WorldPosition();
    auto cmd = ReparentObjects(f.scene, {a, c}, b, 0, true); CHECK(cmd != nullptr);
    CHECK(a->parent == b && c->parent == b && b->children[0] == a && b->children[1] == c && NearlyEqual(a->GetTransform().WorldPosition(), wa));
    std::string moved = Dump(f.scene); undo.Push(std::move(cmd));
    undo.Undo(); CHECK(Dump(f.scene) == original); undo.Redo(); CHECK(Dump(f.scene) == moved); undo.Undo();
    CHECK(ReparentObjects(f.scene, {b}, kid, 0, true) == nullptr);       // into own descendant: refused
    // components
    Json cj = SerializeComponent(*a->Get<MeshRenderer>());
    f.scene.RemoveComponent(a, 2); undo.Push(MakeComponentCommand(f.scene, a->id, 2, cj, false));
    CHECK(a->Get<MeshRenderer>() == nullptr); undo.Undo(); CHECK(a->Get<MeshRenderer>() != nullptr && Dump(f.scene) == original);
}

SZ_TEST(Agriculture_SweepAcrossChunkAndSave) {
    Fixture f;
    auto* object=f.scene.Create("Field");
    auto* field=static_cast<AgriculturalTerrain*>(f.scene.AddComponent(object,"Agricultural Terrain"));
    float original=field->surface(48,32);
    field->sweep(47,32,49,32,.8f,.25f);
    CHECK(field->surface(48,32)<original);
    CHECK(field->changes.size()>=2);
    CHECK(field->revisions[AgriculturalTerrain::chunk(768,512)]>0);
    Fixture loaded;
    CHECK(SceneFromJson(loaded.scene,SceneToJson(f.scene),nullptr).ok());
    auto* copy=loaded.scene.Find(object->id)->Get<AgriculturalTerrain>();
    CHECK(copy && copy->surface(48,32)==field->surface(48,32));
    CHECK(Dump(loaded.scene)==Dump(f.scene));
}

SZ_TEST(Agriculture_WheelAndOverlappingPasses) {
    AgriculturalTerrain field;
    AgriculturalTerrain::Soil soil;
    soil.water=0;
    auto dry=field.wheel(soil,1,.5f);
    soil.water=1;
    auto wet=field.wheel(soil,1,.5f);
    CHECK(wet.sink>dry.sink && wet.adhesion>dry.adhesion && wet.dust<dry.dust);
    field.roll(64,63,64,65,1,.5f);
    auto track=field.soil(1024,1024);
    CHECK(track.state==field.Compacted && track.rut>0 && track.compaction>.6f);
    field.sweep(63,64,65,64,.8f,.3f);
    auto cut=field.soil(1024,1024);
    CHECK(cut.state==field.Plowed && cut.rut==0 && cut.compaction<track.compaction);
    auto original=field.surface(100,100);
    field.sweep(100,100,100,100,.8f,.3f);
    CHECK(field.surface(100,100)==original);
}

SZ_TEST(Agriculture_PlowRightAngleAndHairpin) {
    AgriculturalTerrain field;
    const float width=.72f;
    const float right=1.5707963f;
    field.turnPlow(45,48,48,48,0,0,width,.25f);
    field.turnPlow(48,48,48,48.125f,0,right,width,.25f);
    field.turnPlow(48,48.125f,48,50,right,right,width,.25f);
    field.turnPlow(48,50,48.125f,50,right,0,width,.25f);
    field.turnPlow(48.125f,50,48.25f,49.875f,0,-right,width,.25f);
    field.turnPlow(48.25f,49.875f,48.25f,48.5f,-right,-right,width,.25f);
    for(int i=752;i<=784;++i) {
        CHECK(field.soil(i,768).state==field.Plowed);
        CHECK(std::abs(field.height(i,768)-field.height(i+1,768))<.16f);
    }
    CHECK(field.soil(772,795).state==field.Plowed);
    CHECK(field.soil(800,795).state==field.WheatStubble);
}

SZ_TEST(Agriculture_PlowUpdatesOnlyNearbyRenderPatches) {
    AgriculturalTerrain field;
    field.turnPlow(53.75f,54.f,54.f,54.f,0,0,.72f,.25f);
    field.turnPlow(54.f,54.f,54.f,54.125f,0,1.5707963f,.72f,.25f);
    const int patch=AgriculturalTerrain::patch(54*16);
    size_t dirty=0;
    for(int z=0;z<field.patches;++z) for(int x=0;x<field.patches;++x) {
        if(!field.patchRevisions[z*field.patches+x]) continue;
        ++dirty;
        CHECK(x==patch && z==patch);
    }
    CHECK(dirty==1);
    AgriculturalTerrain boundary;
    boundary.invalidate(64*16,68*16);
    CHECK(std::count_if(std::begin(boundary.patchRevisions),std::end(boundary.patchRevisions),
        [](unsigned revision){ return revision!=0; })==4);
}

SZ_TEST(Agriculture_AsymmetricFurrowAndBounds) {
    AgriculturalTerrain field;
    CHECK(AgriculturalTerrain::furrow(-.065f,10.f,.25f)<-.10f);
    CHECK(AgriculturalTerrain::furrow(.255f,10.f,.25f)>.07f);
    CHECK(std::abs(AgriculturalTerrain::furrow(.5f,10.f,.25f))<.0001f);
    CHECK(std::abs(AgriculturalTerrain::furrow(-.5f,10.f,.25f))<.0001f);
    CHECK(field.height(-1,30)==field.height(0,30));
    CHECK(field.height(4097,30)==field.height(4096,30));
    CHECK(field.soil(1000,1000).state==field.WheatStubble);
}
SZ_TEST(Agriculture_QualitySettingRoundTrip) {
    Fixture f;
    auto* object=f.scene.Create("Field");
    auto* field=static_cast<AgriculturalTerrain*>(f.scene.AddComponent(object,"Agricultural Terrain"));
    field->highResolutionTextures=true;
    Fixture loaded;
    CHECK(SceneFromJson(loaded.scene,SceneToJson(f.scene),nullptr).ok());
    CHECK(loaded.scene.Find(object->id)->Get<AgriculturalTerrain>()->highResolutionTextures);
}

SZ_TEST(Scene_PhysicalCameraLightRoundTrip) {
    Fixture f;
    auto* object=f.scene.Create("Physical camera");
    auto* camera=static_cast<Camera*>(f.scene.AddComponent(object,"Camera"));
    camera->physicalExposure=true;
    camera->iso=800; camera->aperture=2.8f; camera->shutterSeconds=.004f;
    camera->exposureCompensation=-1; camera->whiteBalanceKelvin=4300;
    auto* lamp=f.scene.Create("Physical spot");
    auto* light=static_cast<Light*>(f.scene.AddComponent(lamp,"Light"));
    light->physicalUnits=true; light->type=LightType::Spot;
    light->intensity=1500; light->kelvin=3000; light->innerSpotAngle=12; light->spotAngle=28;
    auto json=SceneToJson(f.scene);
    Fixture loaded;
    CHECK(SceneFromJson(loaded.scene,json,nullptr).ok());
    CHECK(Dump(loaded.scene)==Dump(f.scene));
    CHECK(loaded.scene.Find(object->id)->Get<Camera>()->physicalExposure);
    CHECK(loaded.scene.Find(lamp->id)->Get<Light>()->physicalUnits);
}

SZ_TEST(Scene_PalmGeometryRoundTrip) {
    Fixture f;
    auto* object=f.Cube("Palm fronds");
    object->Get<MeshFilter>()->mesh=BuiltinMesh::PalmCrown;
    auto json=SceneToJson(f.scene);
    Fixture loaded;
    CHECK(SceneFromJson(loaded.scene,json,nullptr).ok());
    CHECK(loaded.scene.Find(object->id)->Get<MeshFilter>()->mesh==BuiltinMesh::PalmCrown);
    CHECK(MakeBuiltinMesh(BuiltinMesh::PalmCrown).vertices.size()>MakeBuiltinMesh(BuiltinMesh::Cube).vertices.size());
}
