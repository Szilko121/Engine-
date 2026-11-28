#include "SzCore/Json.h"
#include <charconv>
#include <cmath>
#include <cstdio>
#include <format>

namespace sz {
const Json* Json::Find(std::string_view key) const {
    if (m_type != Type::Object) return nullptr;
    for (size_t i = 0; i < m_keys.size(); ++i) if (m_keys[i] == key) return &m_items[i];
    return nullptr;
}
const Json& Json::Get(std::string_view key) const { static const Json kNull; const Json* j = Find(key); return j ? *j : kNull; }
void Json::Set(std::string key, Json v) {
    if (m_type != Type::Object) *this = MakeObject();
    for (size_t i = 0; i < m_keys.size(); ++i) if (m_keys[i] == key) { m_items[i] = std::move(v); return; }
    m_keys.push_back(std::move(key)); m_items.push_back(std::move(v));
}

static void EscapeTo(std::string& o, const std::string& s) {
    o += '"';
    for (unsigned char c : s) {
        switch (c) {
        case '"': o += "\\\""; break; case '\\': o += "\\\\"; break;
        case '\n': o += "\\n"; break; case '\r': o += "\\r"; break; case '\t': o += "\\t"; break;
        default:
            if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; } else o += (char)c;
        }
    }
    o += '"';
}

void Json::DumpTo(std::string& o, int indent, int level) const {
    auto nl = [&](int lv) { if (indent > 0) { o += '\n'; o.append((size_t)lv * indent, ' '); } };
    switch (m_type) {
    case Type::Null: o += "null"; break;
    case Type::Bool: o += m_b ? "true" : "false"; break;
    case Type::Number: {
        if (!std::isfinite(m_n)) { o += "null"; break; }
        char buf[64];
        auto r = m_f32 ? std::to_chars(buf, buf + 64, (float)m_n) : std::to_chars(buf, buf + 64, m_n);
        o.append(buf, r.ptr);
        break;
    }
    case Type::String: EscapeTo(o, m_s); break;
    case Type::Array: {
        if (m_items.empty()) { o += "[]"; break; }
        bool inl = m_items.size() <= 16;
        for (auto& it : m_items) if (it.IsArray() || it.IsObject()) { inl = false; break; }
        o += '[';
        for (size_t i = 0; i < m_items.size(); ++i) {
            if (i) o += inl ? ", " : ",";
            if (!inl) nl(level + 1);
            m_items[i].DumpTo(o, indent, level + 1);
        }
        if (!inl) nl(level);
        o += ']';
        break;
    }
    case Type::Object: {
        if (m_items.empty()) { o += "{}"; break; }
        o += '{';
        for (size_t i = 0; i < m_items.size(); ++i) {
            if (i) o += ',';
            nl(level + 1);
            EscapeTo(o, m_keys[i]);
            o += indent > 0 ? ": " : ":";
            m_items[i].DumpTo(o, indent, level + 1);
        }
        nl(level);
        o += '}';
        break;
    }
    }
}
std::string Json::Dump(int indent) const { std::string o; DumpTo(o, indent, 0); if (indent > 0) o += '\n'; return o; }

namespace {
struct Parser {
    std::string_view s; size_t i = 0; std::string err;
    bool Fail(const char* msg) {
        if (err.empty()) {
            int line = 1, col = 1;
            for (size_t k = 0; k < i && k < s.size(); ++k) { if (s[k] == '\n') { ++line; col = 1; } else ++col; }
            err = std::format("JSON {}:{}: {}", line, col, msg);
        }
        return false;
    }
    void Ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i; }
    static void Utf8(std::string& o, unsigned cp) {
        if (cp < 0x80) o += (char)cp;
        else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
        else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    }
    bool Hex4(unsigned& v) {
        if (i + 4 > s.size()) return Fail("truncated \\u escape");
        v = 0;
        for (int k = 0; k < 4; ++k) {
            char c = s[i++]; v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0'; else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10; else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10; else return Fail("bad hex digit");
        }
        return true;
    }
    bool Str(std::string& out) {
        ++i; // opening quote
        while (true) {
            if (i >= s.size()) return Fail("unterminated string");
            char c = s[i++];
            if (c == '"') return true;
            if ((unsigned char)c < 0x20) { --i; return Fail("control character in string"); }
            if (c != '\\') { out += c; continue; }
            if (i >= s.size()) return Fail("unterminated escape");
            char e = s[i++];
            switch (e) {
            case '"': out += '"'; break; case '\\': out += '\\'; break; case '/': out += '/'; break;
            case 'b': out += '\b'; break; case 'f': out += '\f'; break; case 'n': out += '\n'; break;
            case 'r': out += '\r'; break; case 't': out += '\t'; break;
            case 'u': {
                unsigned cp = 0; if (!Hex4(cp)) return false;
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    if (i + 1 < s.size() && s[i] == '\\' && s[i + 1] == 'u') { i += 2; unsigned lo = 0; if (!Hex4(lo)) return false; if (lo < 0xDC00 || lo > 0xDFFF) return Fail("bad surrogate pair"); cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); }
                    else return Fail("lone surrogate");
                }
                Utf8(out, cp); break;
            }
            default: --i; return Fail("invalid escape");
            }
        }
    }
    bool Value(Json& out, int depth) {
        if (depth > 256) return Fail("nesting too deep");
        Ws();
        if (i >= s.size()) return Fail("unexpected end of input");
        char c = s[i];
        if (c == '{') {
            ++i; out = Json::MakeObject(); Ws();
            if (i < s.size() && s[i] == '}') { ++i; return true; }
            while (true) {
                Ws(); if (i >= s.size() || s[i] != '"') return Fail("expected object key");
                std::string key; if (!Str(key)) return false;
                Ws(); if (i >= s.size() || s[i] != ':') return Fail("expected ':'");
                ++i; Json v; if (!Value(v, depth + 1)) return false;
                out.Set(std::move(key), std::move(v));
                Ws(); if (i >= s.size()) return Fail("unterminated object");
                if (s[i] == ',') { ++i; continue; }
                if (s[i] == '}') { ++i; return true; }
                return Fail("expected ',' or '}'");
            }
        }
        if (c == '[') {
            ++i; out = Json::MakeArray(); Ws();
            if (i < s.size() && s[i] == ']') { ++i; return true; }
            while (true) {
                Json v; if (!Value(v, depth + 1)) return false;
                out.Push(std::move(v));
                Ws(); if (i >= s.size()) return Fail("unterminated array");
                if (s[i] == ',') { ++i; continue; }
                if (s[i] == ']') { ++i; return true; }
                return Fail("expected ',' or ']'");
            }
        }
        if (c == '"') { std::string str; if (!Str(str)) return false; out = Json(std::move(str)); return true; }
        if (s.substr(i, 4) == "true") { i += 4; out = Json(true); return true; }
        if (s.substr(i, 5) == "false") { i += 5; out = Json(false); return true; }
        if (s.substr(i, 4) == "null") { i += 4; out = Json(); return true; }
        if (c == '-' || (c >= '0' && c <= '9')) {
            size_t b = i;
            while (i < s.size() && (s[i] == '-' || s[i] == '+' || s[i] == '.' || s[i] == 'e' || s[i] == 'E' || (s[i] >= '0' && s[i] <= '9'))) ++i;
            double v = 0;
            auto r = std::from_chars(s.data() + b, s.data() + i, v);
            if (r.ec != std::errc() || r.ptr != s.data() + i) { i = b; return Fail("invalid number"); }
            out = Json(v); return true;
        }
        return Fail("unexpected character");
    }
};
}

Result<Json> Json::Parse(std::string_view text) {
    Parser p; p.s = text;
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) p.i = 3; // BOM
    Json j;
    if (!p.Value(j, 0)) return Error{p.err};
    p.Ws();
    if (p.i != text.size()) { p.Fail("trailing characters"); return Error{p.err}; }
    return j;
}
} // namespace sz
