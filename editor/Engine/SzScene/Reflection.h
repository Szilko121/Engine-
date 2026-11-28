#pragma once
// Property metadata for components. The Inspector, serializer and undo system are all driven by it,
// so a new component never needs hand-written UI or save/load code.
#include "SzCore/Math.h"
#include "SzCore/Json.h"
#include "SzScene/Component.h"
#include <unordered_map>

namespace sz {
using PropValue = std::variant<bool, int, float, std::string, Vec3, Vec4>;
enum class PropType { Bool, Int, Float, String, Vec3, Color, Enum };

struct PropertyInfo {
    std::string name, label;
    PropType type = PropType::Float;
    std::function<PropValue(const Component&)> get;
    std::function<void(Component&, const PropValue&)> set;
    std::vector<std::string> enumNames;   // Enum only; value is the index
    float minValue = 0, maxValue = 0, speed = 0.05f;
    bool hasRange = false;
};

struct ComponentTypeInfo {
    std::string name, category;
    bool addable = true;
    std::function<std::unique_ptr<Component>()> create;
    std::vector<PropertyInfo> props;
    const PropertyInfo* Find(std::string_view n) const { for (auto& p : props) if (p.name == n) return &p; return nullptr; }
};

Json PropToJson(const PropertyInfo& p, const PropValue& v);
std::optional<PropValue> PropFromJson(const PropertyInfo& p, const Json& j);

class ComponentRegistry {
public:
    const ComponentTypeInfo* Register(ComponentTypeInfo info);
    const ComponentTypeInfo* Find(std::string_view name) const;
    const std::vector<std::unique_ptr<ComponentTypeInfo>>& All() const { return m_types; }
private:
    std::vector<std::unique_ptr<ComponentTypeInfo>> m_types;   // stable addresses: components keep a pointer
};

template <class C>
class ComponentBuilder {
public:
    ComponentBuilder(std::string name, std::string category) {
        m_info.name = std::move(name); m_info.category = std::move(category);
        m_info.create = [] { return std::unique_ptr<Component>(new C()); };
    }
    ComponentBuilder& NotAddable() { m_info.addable = false; return *this; }
    template <class T>
    ComponentBuilder& Prop(std::string name, std::string label, T C::*mem, PropType type, float speed = 0.05f) {
        PropertyInfo p; p.name = std::move(name); p.label = std::move(label); p.type = type; p.speed = speed;
        p.get = [mem](const Component& c) { return PropValue(static_cast<const C&>(c).*mem); };
        p.set = [mem](Component& c, const PropValue& v) { static_cast<C&>(c).*mem = std::get<T>(v); };
        m_info.props.push_back(std::move(p));
        return *this;
    }
    template <class E>
    ComponentBuilder& Enum(std::string name, std::string label, E C::*mem, std::vector<std::string> names) {
        PropertyInfo p; p.name = std::move(name); p.label = std::move(label); p.type = PropType::Enum;
        int maxIdx = (int)names.size() - 1; p.enumNames = std::move(names);
        p.get = [mem](const Component& c) { return PropValue(static_cast<int>(static_cast<const C&>(c).*mem)); };
        p.set = [mem, maxIdx](Component& c, const PropValue& v) { int i = std::get<int>(v); i = i < 0 ? 0 : (i > maxIdx ? maxIdx : i); static_cast<C&>(c).*mem = static_cast<E>(i); };
        m_info.props.push_back(std::move(p));
        return *this;
    }
    ComponentBuilder& Range(float mn, float mx) { m_info.props.back().hasRange = true; m_info.props.back().minValue = mn; m_info.props.back().maxValue = mx; return *this; }
    ComponentTypeInfo Build() { return std::move(m_info); }
private:
    ComponentTypeInfo m_info;
};
} // namespace sz
