#include "TestFramework.h"
#include "SzEditor/EditorActions.h"
using namespace sz; using namespace sz::editor;

namespace {
struct Ctx {
    EditorContext c;
    Ctx() { RegisterBuiltinComponents(c.registry); c.scene = std::make_unique<Scene>(&c.registry); }
    std::string Dump() { return SceneToJson(*c.scene).Dump(2); }
};
}

SZ_TEST(Editor_CreateDeleteUndo) {
    Ctx x; auto& c = x.c;
    BuildDefaultScene(*c.scene); std::string base = x.Dump();
    CHECK(c.scene->Count() == 2 && c.scene->Roots()[0]->tag == "MainCamera");
    GameObject* cube = CreatePrimitiveObject(c, BuiltinMesh::Cube);
    CHECK(c.scene->Count() == 3 && c.selection.active == cube->id && cube->Get<MeshFilter>() && cube->Get<MeshRenderer>());
    CHECK(c.undo.IsDirty());
    std::string withCube = x.Dump();
    c.undo.Undo(); c.selection.Prune(*c.scene); CHECK(x.Dump() == base && c.selection.ids.empty());
    c.undo.Redo(); CHECK(x.Dump() == withCube);
    c.selection.Set(c.scene->Roots().back()->id); DeleteSelection(c); CHECK(c.scene->Count() == 2);
    c.undo.Undo(); CHECK(x.Dump() == withCube);
    CreateLightObject(c, LightType::Point); CreateCameraObject(c); CreateEmptyObject(c, nullptr);
    CHECK(c.scene->Count() == 6);
    while (c.undo.CanUndo()) c.undo.Undo();
    CHECK(c.scene->Count() == 2);                      // only the default scene (created without undo) remains
}

SZ_TEST(Editor_DuplicateCopyPaste) {
    Ctx x; auto& c = x.c;
    GameObject* a = CreatePrimitiveObject(c, BuiltinMesh::Sphere);
    GameObject* kid = c.scene->Create("Kid", a); (void)kid;
    c.selection.Set(a->id);
    DuplicateSelection(c);
    CHECK(c.scene->Count() == 4 && c.scene->Roots().size() == 2);
    CHECK(c.scene->Roots()[1]->name == "Sphere (1)" && c.scene->Roots()[1]->children.size() == 1);
    CHECK(c.selection.ids.size() == 1 && c.selection.active == c.scene->Roots()[1]->id);       // selection moves to the copy
    CopySelection(c); PasteObjects(c, nullptr);
    CHECK(c.scene->Count() == 6 && c.scene->Roots()[2]->name == "Sphere (2)");
    c.undo.Undo(); CHECK(c.scene->Count() == 4); c.undo.Undo(); CHECK(c.scene->Count() == 2);
    c.undo.Redo(); c.undo.Redo(); CHECK(c.scene->Count() == 6);
    SelectAll(c); CHECK(c.selection.ids.size() == 6);
    DeleteSelection(c); CHECK(c.scene->Count() == 0 && c.selection.ids.empty());
    c.undo.Undo(); CHECK(c.scene->Count() == 6);
}

SZ_TEST(Editor_Components) {
    Ctx x; auto& c = x.c;
    GameObject* o = CreateEmptyObject(c, nullptr);
    CHECK(AddComponentToObject(c, o, "Light") && !AddComponentToObject(c, o, "Light"));          // one per type
    CHECK(!AddComponentToObject(c, o, "Transform") && !AddComponentToObject(c, o, "Bogus"));
    static_cast<Light*>(o->components[1].get())->intensity = 7.0f;
    RemoveComponentFromObject(c, o, 1); CHECK(o->components.size() == 1);
    c.undo.Undo(); CHECK(o->components.size() == 2 && static_cast<Light*>(o->components[1].get())->intensity == 7.0f);   // values restored
    c.undo.Undo(); CHECK(o->components.size() == 1);
    RemoveComponentFromObject(c, o, 0); CHECK(o->components.size() == 1);                        // Transform protected
}

SZ_TEST(Editor_AlignWithView) {
    Ctx x; auto& c = x.c;
    GameObject* o = CreatePrimitiveObject(c, BuiltinMesh::Cube);
    o->GetTransform().localScale = {2, 2, 2};
    AlignSelectionWithView(c, TRS({5, 6, 7}, {0, 90, 0}, {1, 1, 1}));
    CHECK(NearlyEqual(o->GetTransform().WorldPosition(), {5, 6, 7}) && NearlyEqual(o->GetTransform().localEuler, {0, 90, 0}, 1e-2f) && o->GetTransform().localScale == Vec3{2, 2, 2});
    c.undo.Undo(); CHECK(o->GetTransform().localPosition == Vec3{});
}

SZ_TEST(Editor_F1_AcceptanceLogic_CreateEditSaveReload) {
    // F1 acceptance, logic part: create an object, move it (gizmo-style), edit it through reflection (Inspector-style),
    // save, reload into a fresh scene -> everything is identical. (The GUI interaction itself needs a local run.)
    Ctx x; auto& c = x.c; BuildDefaultScene(*c.scene);
    GameObject* o = CreatePrimitiveObject(c, BuiltinMesh::Sphere);
    o->name = "Ball";
    Vec3 before = o->GetTransform().localPosition;
    o->GetTransform().SetWorldPosition({3, 1, -2});
    c.undo.Push(MakeSetPropertiesCommand(*c.scene, o->id, 0, {{"position", PropValue(before), PropValue(o->GetTransform().localPosition)}}, "Move"));
    const PropertyInfo* col = c.registry.Find("MeshRenderer")->Find("baseColor");
    PropValue oldColor = col->get(*o->components[2]); col->set(*o->components[2], PropValue(Vec4{0.2f, 0.4f, 0.6f, 1}));
    c.undo.SealTop(); c.undo.Push(MakeSetPropertiesCommand(*c.scene, o->id, 2, {{"baseColor", oldColor, col->get(*o->components[2])}}, "Change Base Color"));
    CHECK(c.undo.IsDirty());
    fs::path f = fs::current_path() / ".sz_f1_accept.szscene";
    CHECK(SaveSceneFile(*c.scene, f).ok()); c.undo.MarkSaved(); CHECK(!c.undo.IsDirty());
    Ctx y; std::vector<std::string> warn;
    CHECK(LoadSceneFile(*y.c.scene, f, &warn).ok() && warn.empty());
    GameObject* r = y.c.scene->Find(o->id);
    CHECK(r && r->name == "Ball" && NearlyEqual(r->GetTransform().WorldPosition(), {3, 1, -2}));
    CHECK(static_cast<MeshRenderer*>(r->components[2].get())->baseColor == (Vec4{0.2f, 0.4f, 0.6f, 1}));
    CHECK(static_cast<MeshFilter*>(r->components[1].get())->mesh == BuiltinMesh::Sphere);
    CHECK(x.Dump() == y.Dump());
    fs::remove(f);
}
