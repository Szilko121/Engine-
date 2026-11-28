#pragma once
#include "SzCore/Types.h"

namespace sz {
// 128-bit random identifier (stable asset identity). Text form: 32 lowercase hex chars.
struct Guid {
    u64 hi = 0, lo = 0;
    bool IsValid() const { return hi != 0 || lo != 0; }
    bool operator==(const Guid&) const = default;
    bool operator<(const Guid& o) const { return hi != o.hi ? hi < o.hi : lo < o.lo; }
    static Guid New();
    static std::optional<Guid> Parse(std::string_view text);
    std::string ToString() const;
};
struct GuidHash { size_t operator()(const Guid& g) const { return (size_t)(g.hi * 0x9E3779B97F4A7C15ull ^ g.lo); } };
} // namespace sz
