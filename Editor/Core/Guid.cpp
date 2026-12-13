#include "Core/Guid.h"

#include <random>

namespace Sage {

Guid Guid::Generate() {
    thread_local std::mt19937_64 rng{ std::random_device{}() ^
                                      (static_cast<uint64_t>(std::random_device{}()) << 32) };
    Guid g;
    do {
        g.hi = rng();
        g.lo = rng();
    } while (!g.IsValid());
    return g;
}

Guid Guid::FromString(std::string_view text) {
    uint64_t parts[2] = { 0, 0 };
    int digits = 0;
    for (const char c : text) {
        if (c == '-') continue;
        uint64_t v;
        if (c >= '0' && c <= '9')      v = static_cast<uint64_t>(c - '0');
        else if (c >= 'a' && c <= 'f') v = static_cast<uint64_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v = static_cast<uint64_t>(c - 'A' + 10);
        else return {};
        if (digits >= 32) return {};
        uint64_t& part = parts[digits / 16];
        part = (part << 4) | v;
        ++digits;
    }
    if (digits != 32) return {};
    return Guid{ parts[0], parts[1] };
}

std::string Guid::ToString() const {
    static const char* kHex = "0123456789abcdef";
    std::string s(32, '0');
    for (int i = 0; i < 16; ++i) {
        s[static_cast<size_t>(i)]      = kHex[(hi >> (60 - 4 * i)) & 0xF];
        s[static_cast<size_t>(16 + i)] = kHex[(lo >> (60 - 4 * i)) & 0xF];
    }
    return s;
}

} // namespace Sage