#include "SzEditor/EditorActions.h"
#include "SzCore/Log.h"

namespace sz::editor {
namespace {
void Finalize(EditorContext& c, std::vector<GameObject*> created, const char* undoName) {
    c.undo.Push(MakeCreateCommand(*c.scene, CaptureSnapshots(*c.scene, created), undoName));
    c.selection.Clear();
    for (auto* o : created) c.selection.Add(o->id);
}
GameObject* MakeObject(EditorContext& c, const char* name, GameObject* parent = nullptr) { return c.scene->Create(name, parent); }
}

std::vector<GameObject*> SelectedObjects(EditorContext& c) {
    std::vector<GameObject*> v;
    for (u64 id : c.selection.ids) if (auto* o = c.scene->Find(id)) v.push_back(o);
    return v;
}

GameObject* CreateEmptyObject(EditorContext& c, GameObject* parent) {
    GameObject* o = MakeObject(c, "GameObject", parent); Finalize(c, {o}, "Create GameObject"); return o;
}
GameObject* CreatePrimitiveObject(EditorContext& c, BuiltinMesh mesh) {
    GameObject* o = MakeObject(c, BuiltinMeshName(mesh));
    static_cast<MeshFilter*>(c.scene->AddComponent(o, "MeshFilter"))->mesh = mesh;
    c.scene->AddComponent(o, "MeshRenderer");
    Finalize(c, {o}, "Create 3D Object"); return o;
}
GameObject* CreateLightObject(EditorContext& c, LightType type) {
    static const char* names[] = {"Directional Light", "Point Light", "Spot Light"};
    GameObject* o = MakeObject(c, names[(int)type]);
    static_cast<Light*>(c.scene->AddComponent(o, "Light"))->type = type;
    if (type == LightType::Directional) { o->GetTransform().localEuler = {50, -30, 0}; o->GetTransform().localPosition = {0, 3, 0}; }
    else o->GetTransform().localPosition = {0, 3, 0};
    Finalize(c, {o}, "Create Light"); return o;
}
GameObject* CreateCameraObject(EditorContext& c) {
    GameObject* o = MakeObject(c, "Camera");
    c.scene->AddComponent(o, "Camera");
    o->GetTransform().localPosition = {0, 1, -10};
    Finalize(c, {o}, "Create Camera"); return o;
}

void DeleteSelection(EditorContext& c) {
    auto roots = FilterTopLevel(SelectedObjects(c));
    if (roots.empty()) return;
    c.undo.Push(MakeDeleteCommand(*c.scene, CaptureSnapshots(*c.scene, roots), "Delete"));
    for (auto* r : roots) c.scene->Destroy(r);
    c.selection.Prune(*c.scene);
}

void DuplicateSelection(EditorContext& c) {
    auto roots = FilterTopLevel(SelectedObjects(c));
    std::vector<GameObject*> created;
    for (auto* r : roots) {
        std::string err;
        auto made = InstantiateObjects(*c.scene, SerializeObjects({r}), r->parent, r->SiblingIndex() + 1, false, nullptr, &err);
        if (made.empty()) { SZ_ERROR("Editor", "Duplicate failed: {}", err); continue; }
        made[0]->name = c.scene->UniqueName(r->name, r->parent);
        created.push_back(made[0]);
    }
    if (!created.empty()) Finalize(c, created, "Duplicate");
}

void CopySelection(EditorContext& c) {
    Json arr = Json::MakeArray();
    for (auto* r : FilterTopLevel(SelectedObjects(c))) { Json part = SerializeObjects({r}); for (auto& it : part.Items()) arr.Push(it); }
    if (arr.Size() == 0) return;
    c.objectClipboard = std::move(arr); c.hasObjectClipboard = true;
}

void PasteObjects(EditorContext& c, GameObject* parent) {
    if (!c.hasObjectClipboard) return;
    std::string err; std::vector<std::string> warn;
    auto made = InstantiateObjects(*c.scene, c.objectClipboard, parent, -1, false, &warn, &err);
    if (made.empty()) { SZ_ERROR("Editor", "Paste failed: {}", err); return; }
    for (auto& w : warn) SZ_WARN("Editor", "{}", w);
    for (auto* o : made) o->name = c.scene->UniqueName(o->name, o->parent);
    Finalize(c, made, "Paste");
}

void SelectAll(EditorContext& c) {
    c.selection.Clear();
    c.scene->ForEach([&](GameObject& o) { c.selection.Add(o.id); });
}

bool AttachScriptAsset(EditorContext& c, GameObject* object, const char* data, size_t size) {
    if (!object || c.playState != PlayState::Stopped || !data || !size || data[size-1] != 0) return false;
    const auto* asset = c.assets.FindByPath(data);
    if (!asset) return false;
    if (asset->type == AssetType::Material) {
        auto* mesh = object->Get<MeshRenderer>();
        if (!mesh || PathFromUtf8(asset->path).extension() != ".mat") return false;
        if (mesh->materialAsset != asset->path) {
            for (int i=0; i<static_cast<int>(object->components.size()); ++i) {
                if (object->components[i].get() != mesh) continue;
                c.undo.SealTop();
                c.undo.Push(MakeSetPropertiesCommand(*c.scene,object->id,i,
                    {{"materialAsset",mesh->materialAsset,asset->path}},"Assign material"));
                mesh->materialAsset = asset->path;
                break;
            }
        }
        c.selectedAssetPath.clear();
        c.selection.Set(object->id);
        return true;
    }
    if (asset->type != AssetType::Script) return false;
    const auto path = PathFromUtf8(asset->path);
    const auto ext = path.extension();
    if (ext == ".cs" || ext == ".cpp") {
        if (object->Get<GameScript>()) return false;
        auto* script = static_cast<GameScript*>(c.scene->AddComponent(object, "GameScript"));
        if (!script) return false;
        script->className = PathToUtf8(path.stem());
        script->native = ext == ".cpp";
        c.undo.Push(MakeComponentCommand(*c.scene, object->id, (int)object->components.size()-1, SerializeComponent(*script), true));
        c.selectedAssetPath.clear();
        c.selection.Set(object->id);
        return true;
    }
    if (ext != ".szscript") return false;
    const auto source = ReadTextFile(c.assets.AbsPath(asset->path));
    if (!source) return false;
    const auto descriptor = Json::Parse(source.value());
    if (!descriptor || descriptor.value().Get("component").AsString() != "CharacterController") return false;
    if (!AddComponentToObject(c, object, "CharacterController")) return false;
    if (!object->Get<Camera>()) AddComponentToObject(c, object, "Camera");
    c.selectedAssetPath.clear();
    c.selection.Set(object->id);
    return true;
}

bool AddComponentToObject(EditorContext& c, GameObject* o, const std::string& typeName) {
    if (!o) return false;
    const ComponentTypeInfo* info = c.registry.Find(typeName);
    if (!info || !info->addable) return false;
    for (auto& comp : o->components) if (comp->typeInfo == info) return false;     // one per type in F1
    Component* comp = c.scene->AddComponent(o, typeName);
    if (!comp) return false;
    c.undo.Push(MakeComponentCommand(*c.scene, o->id, (int)o->components.size() - 1, SerializeComponent(*comp), true));
    return true;
}

void RemoveComponentFromObject(EditorContext& c, GameObject* o, int index) {
    if (!o || index <= 0 || index >= (int)o->components.size()) return;
    Json j = SerializeComponent(*o->components[index]);
    if (c.scene->RemoveComponent(o, index)) c.undo.Push(MakeComponentCommand(*c.scene, o->id, index, std::move(j), false));
}

void AlignSelectionWithView(EditorContext& c, const Mat4& cam) {
    auto objs = FilterTopLevel(SelectedObjects(c));
    std::vector<std::unique_ptr<Command>> cmds;
    for (auto* o : objs) {
        auto& t = o->GetTransform();
        Vec3 p0 = t.localPosition, e0 = t.localEuler;
        Vec3 pos, eul, scl, wp, we, ws;
        Decompose(cam, pos, eul, scl); Decompose(t.WorldMatrix(), wp, we, ws);
        t.SetWorldMatrix(TRS(pos, eul, ws));                       // take position + rotation of the view, keep scale
        std::vector<PropChange> ch;
        if (!(p0 == t.localPosition)) ch.push_back({"position", p0, t.localPosition});
        if (!(e0 == t.localEuler)) ch.push_back({"rotation", e0, t.localEuler});
        if (!ch.empty()) cmds.push_back(MakeSetPropertiesCommand(*c.scene, o->id, 0, std::move(ch), "Align With View"));
    }
    if (!cmds.empty()) c.undo.Push(MakeCompositeCommand(std::move(cmds), "Align With View"));
}

void BuildDefaultScene(Scene& s) {
    GameObject* cam = s.Create("Main Camera");
    s.AddComponent(cam, "Camera"); cam->tag = "MainCamera";
    cam->GetTransform().localPosition = {0, 1, -10};
    GameObject* sun = s.Create("Directional Light");
    s.AddComponent(sun, "Light");
    sun->GetTransform().localPosition = {0, 3, 0}; sun->GetTransform().localEuler = {50, -30, 0};
}
} // namespace sz::editor
