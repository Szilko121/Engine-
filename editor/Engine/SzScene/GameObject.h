#pragma once
#include "SzScene/Components.h"

namespace sz {
class Scene;
class GameObject {
public:
    u64 id = 0;
    std::string name = "GameObject", tag = "Untagged";
    bool active = true;
    int layer = 0;
    bool editorHidden = false, editorLocked = false;     // scene-view visibility / pickability (editor only)
    bool prefabRoot = false;
    GameObject* parent = nullptr;
    std::vector<GameObject*> children;
    std::vector<std::unique_ptr<Component>> components;   // [0] is always the Transform
    Scene* scene = nullptr;

    Transform& GetTransform() { return static_cast<Transform&>(*components[0]); }
    const Transform& GetTransform() const { return static_cast<const Transform&>(*components[0]); }
    template <class T> T* Get() { for (auto& c : components) if (auto* p = dynamic_cast<T*>(c.get())) return p; return nullptr; }
    template <class T> const T* Get() const { for (auto& c : components) if (auto* p = dynamic_cast<const T*>(c.get())) return p; return nullptr; }
    bool ActiveInHierarchy() const { for (const GameObject* o = this; o; o = o->parent) if (!o->active) return false; return true; }
    bool IsDescendantOf(const GameObject* a) const { for (const GameObject* o = parent; o; o = o->parent) if (o == a) return true; return false; }
    int SiblingIndex() const;
};
} // namespace sz
