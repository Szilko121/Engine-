#include "SzScene/SceneCommands.h"
#include <algorithm>

namespace sz {
std::vector<GameObject*> FilterTopLevel(const std::vector<GameObject*>& objs) {
    std::vector<GameObject*> out;
    for (auto* o : objs) {
        bool covered = false;
        for (auto* a : objs) if (a != o && o->IsDescendantOf(a)) { covered = true; break; }
        if (!covered) out.push_back(o);
    }
    return out;
}

std::vector<ObjectSnapshot> CaptureSnapshots(const Scene&, const std::vector<GameObject*>& roots) {
    std::vector<ObjectSnapshot> v;
    for (auto* r : roots) v.push_back({SerializeObjects({r}), r->parent ? r->parent->id : 0, r->SiblingIndex()});
    return v;
}

namespace {
u64 RootId(const ObjectSnapshot& s) { return s.json.At(0).Get("id").AsU64(); }

void Restore(Scene& scene, std::vector<ObjectSnapshot> snaps) {         // ascending (parent,index) keeps final positions exact
    std::stable_sort(snaps.begin(), snaps.end(), [](auto& a, auto& b) { return a.parentId != b.parentId ? a.parentId < b.parentId : a.index < b.index; });
    for (auto& s : snaps) {
        std::string err;
        GameObject* parent = s.parentId ? scene.Find(s.parentId) : nullptr;
        InstantiateObjects(scene, s.json, parent, s.index, true, nullptr, &err);
        if (!err.empty()) SZ_ASSERT(false, "undo/redo: object restore failed");
    }
}
void Remove(Scene& scene, const std::vector<ObjectSnapshot>& snaps) { for (auto& s : snaps) scene.Destroy(scene.Find(RootId(s))); }

class ObjectsCommand : public Command {
public:
    ObjectsCommand(Scene& s, std::vector<ObjectSnapshot> snaps, bool created, std::string n) : m_scene(s), m_snaps(std::move(snaps)), m_created(created), m_name(std::move(n)) {}
    void Undo() override { m_created ? Remove(m_scene, m_snaps) : Restore(m_scene, m_snaps); }
    void Redo() override { m_created ? Restore(m_scene, m_snaps) : Remove(m_scene, m_snaps); }
    std::string Name() const override { return m_name; }
private:
    Scene& m_scene; std::vector<ObjectSnapshot> m_snaps; bool m_created; std::string m_name;
};

struct MoveRec { u64 id, oldParent, newParent; int oldIndex, newIndex; Vec3 oP, oE, oS, nP, nE, nS; };
class ReparentCommand : public Command {
public:
    ReparentCommand(Scene& s, std::vector<MoveRec> m) : m_scene(s), m_moves(std::move(m)) {}
    void Undo() override { for (size_t i = m_moves.size(); i-- > 0;) Apply(m_moves[i], false); }
    void Redo() override { for (auto& m : m_moves) Apply(m, true); }
    std::string Name() const override { return "Reparent"; }
private:
    void Apply(const MoveRec& m, bool fwd) {
        GameObject* o = m_scene.Find(m.id); if (!o) return;
        u64 pid = fwd ? m.newParent : m.oldParent;
        m_scene.SetParent(o, pid ? m_scene.Find(pid) : nullptr, fwd ? m.newIndex : m.oldIndex, false);
        auto& t = o->GetTransform();
        t.localPosition = fwd ? m.nP : m.oP; t.localEuler = fwd ? m.nE : m.oE; t.localScale = fwd ? m.nS : m.oS;
    }
    Scene& m_scene; std::vector<MoveRec> m_moves;
};

class SetPropsCommand : public Command {
public:
    SetPropsCommand(Scene& s, u64 id, int ci, std::vector<PropChange> c, std::string n) : m_scene(s), m_id(id), m_ci(ci), m_changes(std::move(c)), m_name(std::move(n)) {}
    void Undo() override { Apply(false); }
    void Redo() override { Apply(true); }
    std::string Name() const override { return m_name; }
    bool TryMerge(const Command& next) override {
        auto* n = dynamic_cast<const SetPropsCommand*>(&next);
        if (!n || n->m_id != m_id || n->m_ci != m_ci || n->m_changes.size() != 1 || m_changes.size() != 1 || n->m_changes[0].prop != m_changes[0].prop) return false;
        m_changes[0].after = n->m_changes[0].after; return true;
    }
private:
    void Apply(bool fwd) {
        GameObject* o = m_scene.Find(m_id);
        if (!o || m_ci < 0 || m_ci >= (int)o->components.size()) return;
        Component& c = *o->components[m_ci];
        for (auto& ch : m_changes) if (const PropertyInfo* p = c.typeInfo->Find(ch.prop)) p->set(c, fwd ? ch.after : ch.before);
    }
    Scene& m_scene; u64 m_id; int m_ci; std::vector<PropChange> m_changes; std::string m_name;
};

class FieldCommand : public Command {
public:
    FieldCommand(Scene& s, u64 id, ObjectField f, PropValue b, PropValue a) : m_scene(s), m_id(id), m_f(f), m_b(std::move(b)), m_a(std::move(a)) {}
    void Undo() override { if (auto* o = m_scene.Find(m_id)) ApplyObjectField(*o, m_f, m_b); }
    void Redo() override { if (auto* o = m_scene.Find(m_id)) ApplyObjectField(*o, m_f, m_a); }
    std::string Name() const override { return "Change Object"; }
    bool TryMerge(const Command& next) override {
        auto* n = dynamic_cast<const FieldCommand*>(&next);
        if (!n || n->m_id != m_id || n->m_f != m_f || m_f != ObjectField::Name) return false;
        m_a = n->m_a; return true;
    }
private:
    Scene& m_scene; u64 m_id; ObjectField m_f; PropValue m_b, m_a;
};

class ComponentCommand : public Command {
public:
    ComponentCommand(Scene& s, u64 id, int idx, Json j, bool added) : m_scene(s), m_id(id), m_idx(idx), m_json(std::move(j)), m_added(added) {}
    void Undo() override { m_added ? Remove() : Add(); }
    void Redo() override { m_added ? Add() : Remove(); }
    std::string Name() const override { return m_added ? "Add Component" : "Remove Component"; }
private:
    void Add() {
        GameObject* o = m_scene.Find(m_id); if (!o) return;
        if (Component* c = m_scene.AddComponent(o, m_json.Get("type").AsString(), m_idx)) ApplyComponentJson(*c, m_json, nullptr);
    }
    void Remove() { m_scene.RemoveComponent(m_scene.Find(m_id), m_idx); }
    Scene& m_scene; u64 m_id; int m_idx; Json m_json; bool m_added;
};

class EnabledCommand : public Command {
public:
    EnabledCommand(Scene& s, u64 id, int idx, bool b, bool a) : m_scene(s), m_id(id), m_idx(idx), m_b(b), m_a(a) {}
    void Undo() override { Set(m_b); }
    void Redo() override { Set(m_a); }
    std::string Name() const override { return "Toggle Component"; }
private:
    void Set(bool v) { GameObject* o = m_scene.Find(m_id); if (o && m_idx >= 0 && m_idx < (int)o->components.size()) o->components[m_idx]->enabled = v; }
    Scene& m_scene; u64 m_id; int m_idx; bool m_b, m_a;
};

class CompositeCommand : public Command {
public:
    CompositeCommand(std::vector<std::unique_ptr<Command>> c, std::string n) : m_cmds(std::move(c)), m_name(std::move(n)) {}
    void Undo() override { for (size_t i = m_cmds.size(); i-- > 0;) m_cmds[i]->Undo(); }
    void Redo() override { for (auto& c : m_cmds) c->Redo(); }
    std::string Name() const override { return m_name; }
private:
    std::vector<std::unique_ptr<Command>> m_cmds; std::string m_name;
};
} // namespace

std::unique_ptr<Command> MakeCreateCommand(Scene& s, std::vector<ObjectSnapshot> v, std::string n) { return std::make_unique<ObjectsCommand>(s, std::move(v), true, std::move(n)); }
std::unique_ptr<Command> MakeDeleteCommand(Scene& s, std::vector<ObjectSnapshot> v, std::string n) { return std::make_unique<ObjectsCommand>(s, std::move(v), false, std::move(n)); }

std::unique_ptr<Command> ReparentObjects(Scene& scene, const std::vector<GameObject*>& objs, GameObject* np, int index, bool keepWorld) {
    std::vector<MoveRec> moves;
    int target = index;
    for (auto* o : FilterTopLevel(objs)) {
        if (np && (np == o || np->IsDescendantOf(o))) continue;
        MoveRec m{};
        m.id = o->id; m.oldParent = o->parent ? o->parent->id : 0; m.oldIndex = o->SiblingIndex();
        auto& t = o->GetTransform(); m.oP = t.localPosition; m.oE = t.localEuler; m.oS = t.localScale;
        int at = target;
        if (at >= 0 && o->parent == np && m.oldIndex < at) --at;           // removal shifts later siblings
        if (!scene.SetParent(o, np, at, keepWorld)) continue;
        m.newParent = np ? np->id : 0; m.newIndex = o->SiblingIndex();
        m.nP = t.localPosition; m.nE = t.localEuler; m.nS = t.localScale;
        moves.push_back(m);
        if (target >= 0) target = m.newIndex + 1;
    }
    if (moves.empty()) return nullptr;
    return std::make_unique<ReparentCommand>(scene, std::move(moves));
}

std::unique_ptr<Command> MakeSetPropertiesCommand(Scene& s, u64 id, int ci, std::vector<PropChange> c, std::string n) { return std::make_unique<SetPropsCommand>(s, id, ci, std::move(c), std::move(n)); }

void ApplyObjectField(GameObject& o, ObjectField f, const PropValue& v) {
    switch (f) {
    case ObjectField::Name: o.name = std::get<std::string>(v); break;
    case ObjectField::Tag: o.tag = std::get<std::string>(v); break;
    case ObjectField::Active: o.active = std::get<bool>(v); break;
    case ObjectField::Hidden: o.editorHidden = std::get<bool>(v); break;
    case ObjectField::Locked: o.editorLocked = std::get<bool>(v); break;
    case ObjectField::Layer: o.layer = std::get<int>(v); break;
    }
}
std::unique_ptr<Command> MakeSetObjectFieldCommand(Scene& s, u64 id, ObjectField f, PropValue b, PropValue a) { return std::make_unique<FieldCommand>(s, id, f, std::move(b), std::move(a)); }
std::unique_ptr<Command> MakeComponentCommand(Scene& s, u64 id, int idx, Json j, bool added) { return std::make_unique<ComponentCommand>(s, id, idx, std::move(j), added); }
std::unique_ptr<Command> MakeComponentEnabledCommand(Scene& s, u64 id, int idx, bool b, bool a) { return std::make_unique<EnabledCommand>(s, id, idx, b, a); }
std::unique_ptr<Command> MakeCompositeCommand(std::vector<std::unique_ptr<Command>> c, std::string n) { return std::make_unique<CompositeCommand>(std::move(c), std::move(n)); }
} // namespace sz
