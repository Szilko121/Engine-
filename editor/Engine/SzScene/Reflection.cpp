#include "SzScene/Reflection.h"

namespace sz {
Json PropToJson(const PropertyInfo& p, const PropValue& v) {
    switch (p.type) {
    case PropType::Bool: return Json(std::get<bool>(v));
    case PropType::Int: return Json(std::get<int>(v));
    case PropType::Float: return Json(std::get<float>(v));
    case PropType::String: return Json(std::get<std::string>(v));
    case PropType::Vec3: { auto& a = std::get<Vec3>(v); Json j = Json::MakeArray(); j.Push(a.x); j.Push(a.y); j.Push(a.z); return j; }
    case PropType::Color: { auto& a = std::get<Vec4>(v); Json j = Json::MakeArray(); j.Push(a.x); j.Push(a.y); j.Push(a.z); j.Push(a.w); return j; }
    case PropType::Enum: { int i = std::get<int>(v); return (i >= 0 && i < (int)p.enumNames.size()) ? Json(p.enumNames[i]) : Json(i); }
    }
    return Json();
}

std::optional<PropValue> PropFromJson(const PropertyInfo& p, const Json& j) {
    switch (p.type) {
    case PropType::Bool: if (j.IsBool()) return PropValue(j.AsBool()); break;
    case PropType::Int: if (j.IsNumber()) return PropValue(j.AsInt()); break;
    case PropType::Float: if (j.IsNumber()) return PropValue(j.AsFloat()); break;
    case PropType::String: if (j.IsString()) return PropValue(j.AsString()); break;
    case PropType::Vec3: if (j.IsArray() && j.Size() == 3 && j.At(0).IsNumber() && j.At(1).IsNumber() && j.At(2).IsNumber()) return PropValue(Vec3{j.At(0).AsFloat(), j.At(1).AsFloat(), j.At(2).AsFloat()}); break;
    case PropType::Color: if (j.IsArray() && j.Size() == 4 && j.At(0).IsNumber() && j.At(1).IsNumber() && j.At(2).IsNumber() && j.At(3).IsNumber()) return PropValue(Vec4{j.At(0).AsFloat(), j.At(1).AsFloat(), j.At(2).AsFloat(), j.At(3).AsFloat()}); break;
    case PropType::Enum:
        if (j.IsString()) { for (size_t i = 0; i < p.enumNames.size(); ++i) if (p.enumNames[i] == j.AsString()) return PropValue((int)i); }
        else if (j.IsNumber()) return PropValue(j.AsInt());
        break;
    }
    return std::nullopt;
}

const ComponentTypeInfo* ComponentRegistry::Register(ComponentTypeInfo info) {
    m_types.push_back(std::make_unique<ComponentTypeInfo>(std::move(info)));
    return m_types.back().get();
}
const ComponentTypeInfo* ComponentRegistry::Find(std::string_view name) const {
    for (auto& t : m_types) if (t->name == name) return t.get();
    return nullptr;
}
} // namespace sz
