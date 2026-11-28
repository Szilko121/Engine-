#include "SzScene/SceneSerializer.h"
#include <format>
#include <unordered_map>

namespace sz {
Json SerializeComponent(const Component& c) {
    Json j = Json::MakeObject(), props = Json::MakeObject();
    j.Set("type", c.typeInfo->name);
    j.Set("enabled", c.enabled);
    for (auto& p : c.typeInfo->props) props.Set(p.name, PropToJson(p, p.get(c)));
    if(auto* field=dynamic_cast<const AgriculturalTerrain*>(&c); field && !field->changes.empty()) {
        Json chunks=Json::MakeObject();
        for(const auto& [tile,cells]:field->changes) {
            Json rows=Json::MakeArray();
            for(const auto& [id,soil]:cells) {
                Json row=Json::MakeArray();
                row.Push(id); row.Push(soil.displacement); row.Push(soil.direction); row.Push(soil.water); row.Push(int(soil.state));
                row.Push(soil.compaction); row.Push(soil.rut); row.Push(soil.residue);
                rows.Push(std::move(row));
            }
            chunks.Set(std::to_string(tile),std::move(rows));
        }
        j.Set("soilVersion",2); j.Set("soilChunks",std::move(chunks));
    }
    j.Set("props", std::move(props));
    return j;
}

void ApplyComponentJson(Component& c, const Json& j, std::vector<std::string>* warn) {
    auto w = [&](std::string m) { if (warn) warn->push_back(std::move(m)); };
    if (const Json* e = j.Find("enabled")) c.enabled = e->AsBool(true);
    if(auto* field=dynamic_cast<AgriculturalTerrain*>(&c); field && (j.Get("soilVersion").AsInt()==1 || j.Get("soilVersion").AsInt()==2)) {
        auto& chunks=j.Get("soilChunks");
        field->changes.clear();
        const bool legacy=j.Get("soilVersion").AsInt()==1;
        const int oldSamples=legacy ? 64 : field->samples;
        std::map<std::pair<int,int>,AgriculturalTerrain::Soil> old;
        for(int tile=0;tile<field->tiles*field->tiles;++tile) {
            auto* rows=chunks.Find(std::to_string(tile));
            if(!rows || !rows->IsArray()) continue;
            for(auto& row:rows->Items()) if(row.IsArray() && (row.Size()==3 || row.Size()==5 || row.Size()==8)) {
                int id=row.At(0).AsInt(-1);
                if(id>=0 && id<(oldSamples+1)*(oldSamples+1)) {
                    int x=(tile%field->tiles)*oldSamples+id%(oldSamples+1);
                    int z=(tile/field->tiles)*oldSamples+id/(oldSamples+1);
                    old[{x,z}]={row.At(1).AsFloat(),row.At(2).AsFloat(),row.Size()>=5?row.At(3).AsFloat():-1.f,
                            row.Size()>=5?AgriculturalTerrain::State(std::clamp(row.At(4).AsInt(),0,9)):AgriculturalTerrain::Plowed,
                            row.Size()==8?row.At(5).AsFloat():.42f,row.Size()==8?row.At(6).AsFloat():0.f,row.Size()==8?row.At(7).AsFloat():.16f};
                }
            }
        }
        const int ratio=field->samples/oldSamples;
        std::map<int,AgriculturalTerrain::Cells> upgraded;
        const auto lookup=[&](int x,int z) {
            auto it=old.find({x,z});
            return it==old.end()?field->soil(x*ratio,z*ratio):it->second;
        };
        for(auto& [coord,value]:old) {
            auto [x,z]=coord;
            for(int j=std::max(0,z*ratio-ratio+1);j<=(z+1)*ratio-1 && j<=field->samples*field->tiles;++j)
            for(int i=std::max(0,x*ratio-ratio+1);i<=(x+1)*ratio-1 && i<=field->samples*field->tiles;++i) {
                int a=i/ratio,b=j/ratio;
                float u=float(i%ratio)/ratio,v=float(j%ratio)/ratio;
                auto soil=lookup((i+ratio/2)/ratio,(j+ratio/2)/ratio);
                soil.displacement=std::lerp(std::lerp(lookup(a,b).displacement,lookup(a+1,b).displacement,u),
                    std::lerp(lookup(a,b+1).displacement,lookup(a+1,b+1).displacement,u),v);
                upgraded[field->chunk(i,j)][field->cell(i,j)]=soil;
            }
        }
        field->changes=std::move(upgraded);
        for(auto& revision:field->revisions) ++revision;
        for(auto& revision:field->patchRevisions) ++revision;
    }
    const Json* props = j.Find("props");
    if (!props || !props->IsObject()) return;
    for (size_t i = 0; i < props->Size(); ++i) {
        const std::string& key = props->Keys()[i];
        const PropertyInfo* p = c.typeInfo->Find(key);
        if (!p) { w(std::format("{}: unknown property '{}' ignored", c.typeInfo->name, key)); continue; }
        auto v = PropFromJson(*p, props->At(i));
        if (!v) { w(std::format("{}.{}: invalid value, default kept", c.typeInfo->name, key)); continue; }
        p->set(c, *v);
    }
}

static void EmitObject(const GameObject* o, bool isRoot, Json& arr) {
    Json j = Json::MakeObject();
    j.Set("id", o->id); j.Set("name", o->name); j.Set("active", o->active); j.Set("tag", o->tag); j.Set("layer", o->layer);
    if (!isRoot && o->parent) j.Set("parent", o->parent->id);
    if (o->editorHidden) j.Set("hidden", true);
    if (o->editorLocked) j.Set("locked", true);
    if (o->prefabRoot) j.Set("prefabRoot", true);
    Json comps = Json::MakeArray();
    for (auto& c : o->components) comps.Push(SerializeComponent(*c));
    j.Set("components", std::move(comps));
    arr.Push(std::move(j));
    for (auto* k : o->children) EmitObject(k, false, arr);
}

Json SerializeObjects(const std::vector<const GameObject*>& roots) {
    Json arr = Json::MakeArray();
    for (auto* r : roots) EmitObject(r, true, arr);
    return arr;
}

std::vector<GameObject*> InstantiateObjects(Scene& scene, const Json& objs, GameObject* parent, int index, bool keepIds,
                                            std::vector<std::string>* warn, std::string* err) {
    auto fail = [&](std::string m) { if (err) *err = std::move(m); return std::vector<GameObject*>{}; };
    auto w = [&](std::string m) { if (warn) warn->push_back(std::move(m)); };
    if (!objs.IsArray()) return fail("'objects' is missing or not an array");

    struct Item { const Json* j; u64 oldId; bool hasParent = false; u64 parentOld = 0; GameObject* go = nullptr; };
    std::vector<Item> items; std::unordered_map<u64, size_t> byOld;
    for (size_t i = 0; i < objs.Size(); ++i) {
        const Json& o = objs.At(i);
        if (!o.IsObject()) return fail(std::format("object #{} is not a JSON object", i));
        const Json* idj = o.Find("id");
        if (!idj || !idj->IsNumber() || idj->AsNumber() < 1) return fail(std::format("object #{}: missing or invalid id", i));
        u64 id = idj->AsU64();
        if (!byOld.emplace(id, i).second) return fail(std::format("duplicate object id {}", id));
        Item it{&o, id};
        if (const Json* pj = o.Find("parent"); pj && !pj->IsNull()) {
            if (!pj->IsNumber()) return fail(std::format("object {}: invalid parent", id));
            it.hasParent = true; it.parentOld = pj->AsU64();
        }
        items.push_back(it);
    }
    for (auto& it : items) if (it.hasParent && !byOld.count(it.parentOld)) return fail(std::format("object {}: parent {} does not exist", it.oldId, it.parentOld));
    for (auto& it : items) {                                      // cycle check
        size_t steps = 0; const Item* cur = &it;
        while (cur->hasParent) { cur = &items[byOld[cur->parentOld]]; if (++steps > items.size()) return fail(std::format("object {}: parent cycle", it.oldId)); }
    }
    if (keepIds) for (auto& it : items) if (scene.Find(it.oldId)) return fail(std::format("object id {} already exists in the scene", it.oldId));

    for (auto& it : items) {
        const Json& o = *it.j;
        std::string name = o.Get("name").AsString();
        it.go = scene.Create(name.empty() ? "GameObject" : name, nullptr, -1, keepIds ? it.oldId : 0);
        it.go->active = o.Get("active").AsBool(true);
        it.go->tag = o.Find("tag") ? o.Get("tag").AsString() : "Untagged";
        it.go->layer = o.Get("layer").AsInt(0);
        it.go->editorHidden = o.Get("hidden").AsBool(false);
        it.go->editorLocked = o.Get("locked").AsBool(false);
        it.go->prefabRoot = o.Get("prefabRoot").AsBool(false);
        const Json* comps = o.Find("components");
        if (comps && comps->IsArray())
            for (size_t k = 0; k < comps->Size(); ++k) {
                const Json& cj = comps->At(k);
                const std::string& type = cj.Get("type").AsString();
                Component* c = nullptr;
                if (type == "Transform") c = it.go->components[0].get();
                else c = scene.AddComponent(it.go, type);
                if (!c) { w(std::format("object '{}': unknown or invalid component type '{}' dropped", it.go->name, type)); continue; }
                ApplyComponentJson(*c, cj, warn);
            }
    }
    std::vector<GameObject*> roots; int at = index;
    for (auto& it : items) {
        if (it.hasParent) scene.SetParent(it.go, items[byOld[it.parentOld]].go, -1, false);
        else { roots.push_back(it.go); scene.SetParent(it.go, parent, at >= 0 ? at++ : -1, false); }
    }
    return roots;
}

Json SceneToJson(const Scene& scene) {
    Json j = Json::MakeObject();
    j.Set("format", "szscene"); j.Set("version", kSceneFormatVersion); j.Set("name", scene.name);
    std::vector<const GameObject*> roots(scene.Roots().begin(), scene.Roots().end());
    j.Set("objects", SerializeObjects(roots));
    return j;
}

Result<void> SceneFromJson(Scene& scene, const Json& j, std::vector<std::string>* warn) {
    if (!j.IsObject() || j.Get("format").AsString() != "szscene") return Error{"Not a .szscene file (missing format tag)"};
    int ver = j.Get("version").AsInt(0);
    if (ver < 1) return Error{"Invalid scene version"};
    if (ver > kSceneFormatVersion) return Error{std::format("Scene version {} is newer than supported version {}", ver, kSceneFormatVersion)};
    scene.Clear();
    scene.name = j.Get("name").AsString();
    std::string err;
    InstantiateObjects(scene, j.Get("objects"), nullptr, -1, true, warn, &err);
    if (!err.empty()) { scene.Clear(); return Error{"Corrupt scene: " + err}; }
    return {};
}

Result<void> SaveSceneFile(const Scene& scene, const fs::path& path) { return WriteTextFileAtomic(path, SceneToJson(scene).Dump(2)); }

Result<void> LoadSceneFile(Scene& scene, const fs::path& path, std::vector<std::string>* warn) {
    auto text = ReadTextFile(path);
    if (!text) return Error{text.error()};
    auto json = Json::Parse(text.value());
    if (!json) return Error{std::format("{}: {}", PathToUtf8(path), json.error())};
    auto r = SceneFromJson(scene, json.value(), warn);
    if (!r) return Error{std::format("{}: {}", PathToUtf8(path), r.error())};
    if (scene.name.empty()) scene.name = PathToUtf8(path.stem());
    return {};
}
} // namespace sz
