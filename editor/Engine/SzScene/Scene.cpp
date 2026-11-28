#include "SzScene/Scene.h"
#include <algorithm>

namespace sz {
Component* Scene::AttachComponent(GameObject* obj, const ComponentTypeInfo* info, int index) {
    auto c = info->create();
    c->typeInfo = info; c->owner = obj;
    Component* raw = c.get();
    if (index < 0 || index > (int)obj->components.size()) index = (int)obj->components.size();
    obj->components.insert(obj->components.begin() + index, std::move(c));
    return raw;
}

GameObject* Scene::Create(const std::string& objName, GameObject* parent, int index, u64 forceId) {
    const ComponentTypeInfo* tinfo = m_registry->Find("Transform");
    SZ_ASSERT(tinfo != nullptr, "Transform component type is not registered");
    auto obj = std::make_unique<GameObject>();
    if (forceId) { SZ_ASSERT(!m_objects.count(forceId), "object id already in use"); obj->id = forceId; m_nextId = std::max(m_nextId, forceId + 1); }
    else obj->id = m_nextId++;
    obj->name = objName; obj->scene = this;
    GameObject* raw = obj.get();
    m_objects.emplace(raw->id, std::move(obj));
    AttachComponent(raw, tinfo, 0);
    auto& list = parent ? parent->children : m_roots;
    if (index < 0 || index > (int)list.size()) index = (int)list.size();
    list.insert(list.begin() + index, raw);
    raw->parent = parent;
    return raw;
}

void Scene::Destroy(GameObject* obj) {
    if (!obj) return;
    auto kids = obj->children;
    for (auto* k : kids) Destroy(k);
    auto& list = obj->parent ? obj->parent->children : m_roots;
    list.erase(std::remove(list.begin(), list.end(), obj), list.end());
    m_objects.erase(obj->id);
}
void Scene::Clear() { m_roots.clear(); m_objects.clear(); m_nextId = 1; }
GameObject* Scene::Find(u64 id) const { auto it = m_objects.find(id); return it == m_objects.end() ? nullptr : it->second.get(); }

bool Scene::SetParent(GameObject* o, GameObject* np, int index, bool keepWorld) {
    if (!o || (np && (np == o || np->IsDescendantOf(o)))) return false;
    Mat4 world = o->GetTransform().WorldMatrix();
    GameObject* old = o->parent;
    auto& oldList = old ? old->children : m_roots;
    oldList.erase(std::remove(oldList.begin(), oldList.end(), o), oldList.end());
    auto& newList = np ? np->children : m_roots;
    if (index < 0 || index > (int)newList.size()) index = (int)newList.size();
    newList.insert(newList.begin() + index, o);
    o->parent = np;
    if (keepWorld && old != np) o->GetTransform().SetWorldMatrix(world);
    return true;
}

Component* Scene::AddComponent(GameObject* obj, const std::string& typeName, int index) {
    const ComponentTypeInfo* info = m_registry->Find(typeName);
    if (!obj || !info || !info->addable) return nullptr;
    if (index == 0) index = 1;   // keep Transform first
    return AttachComponent(obj, info, index);
}
bool Scene::RemoveComponent(GameObject* obj, int index) {
    if (!obj || index <= 0 || index >= (int)obj->components.size()) return false;
    obj->components.erase(obj->components.begin() + index);
    return true;
}

void Scene::ForEach(const std::function<void(GameObject&)>& fn) const {
    std::function<void(GameObject*)> rec = [&](GameObject* o) { fn(*o); auto kids = o->children; for (auto* k : kids) rec(k); };
    auto roots = m_roots;
    for (auto* r : roots) rec(r);
}

std::string Scene::UniqueName(const std::string& base, const GameObject* parent) const {
    std::string stem = base;
    if (stem.size() > 4 && stem.back() == ')') {                       // strip an existing " (n)" suffix
        size_t p = stem.rfind(" (");
        if (p != std::string::npos) {
            bool digits = stem.size() - p > 3;
            for (size_t i = p + 2; i + 1 < stem.size(); ++i) digits = digits && std::isdigit((unsigned char)stem[i]);
            if (digits) stem = stem.substr(0, p);
        }
    }
    const auto& sib = parent ? parent->children : m_roots;
    auto exists = [&](const std::string& n) { for (auto* s : sib) if (s->name == n) return true; return false; };
    if (!exists(stem)) return stem;
    for (int i = 1;; ++i) { std::string n = stem + " (" + std::to_string(i) + ")"; if (!exists(n)) return n; }
}
} // namespace sz
