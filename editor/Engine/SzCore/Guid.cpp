#include "SzCore/Guid.h"
#include <random>
#include <cstdio>

namespace sz {
Guid Guid::New() {
    thread_local std::mt19937_64 rng([] { std::random_device rd; return (std::uint64_t(rd()) << 32) ^ rd(); }());
    Guid g;
    do { g.hi = rng(); g.lo = rng(); } while (!g.IsValid());
    return g;
}
std::string Guid::ToString() const { char b[40]; std::snprintf(b, sizeof b, "%016llx%016llx", (unsigned long long)hi, (unsigned long long)lo); return b; }
std::optional<Guid> Guid::Parse(std::string_view t) {
    if (t.size() != 32) return std::nullopt;
    u64 v[2] = {0, 0};
    for (size_t i = 0; i < 32; ++i) {
        char c = t[i]; unsigned d;
        if (c >= '0' && c <= '9') d = c - '0'; else if (c >= 'a' && c <= 'f') d = c - 'a' + 10; else if (c >= 'A' && c <= 'F') d = c - 'A' + 10; else return std::nullopt;
        v[i / 16] = (v[i / 16] << 4) | d;
    }
    Guid g{v[0], v[1]};
    if (!g.IsValid()) return std::nullopt;
    return g;
}
} // namespace sz
