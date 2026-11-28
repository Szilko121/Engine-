#pragma once
#include "SzScene/GameObject.h"
#include <unordered_map>

namespace sz {
class Scene {
public:
    explicit Scene(const ComponentRegistry* registry) : m_registry(registry) {}
    Scene(const Scene&) = delete; Scene& operator=(const Scene&) = delete;

    const ComponentRegistry& Registry() const { return *m_registry; }
    std::string name = "Untitled";

    // index < 0 -> append. forceId != 0 is used when restoring saved/undone objects.
    GameObject* Create(const std::string& objName, GameObject* parent = nullptr, int index = -1, u64 forceId = 0);
    void Destroy(GameObject* obj);                      // destroys the whole subtree
    void Clear();
    GameObject* Find(u64 id) const;
    const std::vector<GameObject*>& Roots() const { return m_roots; }
    size_t Count() const { return m_objects.size(); }
    // Index is the final position among the new siblings. Fails (false) if it would create a cycle.
    bool SetParent(GameObject* obj, GameObject* parent, int index = -1, bool keepWorld = true);
    Component* AddComponent(GameObject* obj, const std::string& typeName, int index = -1);   // refuses non-addable types
    bool RemoveComponent(GameObject* obj, int index);                                          // index 0 (Transform) is protected
    void ForEach(const std::function<void(GameObject&)>& fn) const;                            // depth-first, hierarchy order
    std::string UniqueName(const std::string& base, const GameObject* parent) const;          // "Cube" -> "Cube (1)"
private:
    Component* AttachComponent(GameObject* obj, const ComponentTypeInfo* info, int index);
    const ComponentRegistry* m_registry;
    std::unordered_map<u64, std::unique_ptr<GameObject>> m_objects;
    std::vector<GameObject*> m_roots;
    u64 m_nextId = 1;
};
} // namespace sz
