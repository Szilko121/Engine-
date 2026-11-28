#pragma once
#include "SzCore/Types.h"
#include <type_traits>

namespace sz {
// Small ordered JSON value. Objects keep insertion order (deterministic, diff-friendly files).
// Numbers are doubles; integers up to 2^53 round-trip exactly. NaN/Inf are written as null.
class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    Json() = default;
    Json(bool b) : m_type(Type::Bool), m_b(b) {}
    Json(double n) : m_type(Type::Number), m_n(n) {}
    Json(float n) : m_type(Type::Number), m_f32(true), m_n(n) {}
    template <class I, class = std::enable_if_t<std::is_integral_v<I> && !std::is_same_v<I, bool>>>
    Json(I n) : m_type(Type::Number), m_n(static_cast<double>(n)) {}
    Json(const char* s) : m_type(Type::String), m_s(s) {}
    Json(std::string s) : m_type(Type::String), m_s(std::move(s)) {}
    Json(std::string_view s) : m_type(Type::String), m_s(s) {}

    static Json MakeArray() { Json j; j.m_type = Type::Array; return j; }
    static Json MakeObject() { Json j; j.m_type = Type::Object; return j; }

    Type GetType() const { return m_type; }
    bool IsNull() const { return m_type == Type::Null; }
    bool IsBool() const { return m_type == Type::Bool; }
    bool IsNumber() const { return m_type == Type::Number; }
    bool IsString() const { return m_type == Type::String; }
    bool IsArray() const { return m_type == Type::Array; }
    bool IsObject() const { return m_type == Type::Object; }

    bool AsBool(bool d = false) const { return IsBool() ? m_b : d; }
    double AsNumber(double d = 0) const { return IsNumber() ? m_n : d; }
    int AsInt(int d = 0) const { return IsNumber() ? static_cast<int>(m_n) : d; }
    float AsFloat(float d = 0) const { return IsNumber() ? static_cast<float>(m_n) : d; }
    u64 AsU64(u64 d = 0) const { return IsNumber() && m_n >= 0 ? static_cast<u64>(m_n) : d; }
    const std::string& AsString() const { return m_s; }

    size_t Size() const { return m_items.size(); }
    const Json& At(size_t i) const { return m_items[i]; }
    Json& At(size_t i) { return m_items[i]; }
    void Push(Json v) { if (m_type != Type::Array) { *this = MakeArray(); } m_items.push_back(std::move(v)); }
    const std::vector<Json>& Items() const { return m_items; }          // array items or object values
    const std::vector<std::string>& Keys() const { return m_keys; }     // object keys (parallel to Items)

    const Json* Find(std::string_view key) const;
    const Json& Get(std::string_view key) const;                        // null Json if missing
    void Set(std::string key, Json v);

    std::string Dump(int indent = 2) const;
    static Result<Json> Parse(std::string_view text);

private:
    void DumpTo(std::string& out, int indent, int level) const;
    Type m_type = Type::Null;
    bool m_b = false, m_f32 = false;
    double m_n = 0;
    std::string m_s;
    std::vector<Json> m_items;
    std::vector<std::string> m_keys;
};
} // namespace sz
