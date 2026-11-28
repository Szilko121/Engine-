#pragma once
// Tiny dependency-free test harness (no gtest needed; runs on Windows and Linux).
#include <cstdio>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

namespace sztest {
struct Case { const char* name; std::function<void()> fn; };
inline std::vector<Case>& Registry() { static std::vector<Case> r; return r; }
inline int& Failures() { static int f = 0; return f; }
struct Registrar { Registrar(const char* n, std::function<void()> f) { Registry().push_back({n, std::move(f)}); } };
}
#define SZ_TEST(name) static void name(); static ::sztest::Registrar reg_##name(#name, name); static void name()
#define CHECK(...) do { if (!(__VA_ARGS__)) { std::printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #__VA_ARGS__); ++::sztest::Failures(); } } while (0)
#define CHECK_NEAR(a, b, eps) do { double _a = (a), _b = (b); if (std::fabs(_a - _b) > (eps)) { std::printf("    FAIL %s:%d: %s ~ %s (%g vs %g)\n", __FILE__, __LINE__, #a, #b, _a, _b); ++::sztest::Failures(); } } while (0)
