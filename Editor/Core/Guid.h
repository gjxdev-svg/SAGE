#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace Sage {

// 128-bit identifier. Entities and assets keep the same Guid for their whole life,
// across saves, loads, renames and moves.
struct Guid {
    uint64_t hi = 0;
    uint64_t lo = 0;

    bool IsValid() const { return hi != 0 || lo != 0; }

    static Guid Generate();                          // random, thread-safe
    static Guid FromString(std::string_view text);   // 32 hex digits (dashes ignored); invalid Guid on failure
    std::string ToString() const;                    // 32 lowercase hex digits

    friend bool operator==(const Guid& a, const Guid& b) { return a.hi == b.hi && a.lo == b.lo; }
    friend bool operator!=(const Guid& a, const Guid& b) { return !(a == b); }
    friend bool operator<(const Guid& a, const Guid& b)  { return a.hi != b.hi ? a.hi < b.hi : a.lo < b.lo; }
};

} // namespace Sage

namespace std {
template <>
struct hash<Sage::Guid> {
    size_t operator()(const Sage::Guid& g) const noexcept {
        return static_cast<size_t>((g.hi * 0x9E3779B97F4A7C15ull) ^ (g.lo + 0x7F4A7C15ull + (g.hi << 6)));
    }
};
} // namespace std