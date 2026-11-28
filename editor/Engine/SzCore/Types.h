#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>
#include <memory>
#include <optional>
#include <variant>
#include <functional>
#include <utility>

namespace sz {
using u8 = std::uint8_t;   using u16 = std::uint16_t;
using u32 = std::uint32_t; using u64 = std::uint64_t;
using i32 = std::int32_t;  using i64 = std::int64_t;

struct Error { std::string message; };

// Minimal expected-like result type (C++20, no std::expected).
template <class T>
class Result {
public:
    Result(T v) : m_v(std::move(v)) {}
    Result(Error e) : m_v(std::move(e)) {}
    bool ok() const { return m_v.index() == 0; }
    explicit operator bool() const { return ok(); }
    T& value() { return std::get<0>(m_v); }
    const T& value() const { return std::get<0>(m_v); }
    const std::string& error() const { return std::get<1>(m_v).message; }
private:
    std::variant<T, Error> m_v;
};

template <>
class Result<void> {
public:
    Result() = default;
    Result(Error e) : m_err(std::move(e.message)), m_ok(false) {}
    bool ok() const { return m_ok; }
    explicit operator bool() const { return m_ok; }
    const std::string& error() const { return m_err; }
private:
    std::string m_err;
    bool m_ok = true;
};

namespace detail { [[noreturn]] void AssertFailed(const char* expr, const char* msg, const char* file, int line); }
} // namespace sz

#define SZ_ASSERT(cond, msg) do { if (!(cond)) ::sz::detail::AssertFailed(#cond, msg, __FILE__, __LINE__); } while (0)
