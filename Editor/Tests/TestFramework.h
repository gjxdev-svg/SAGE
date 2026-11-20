#pragma once

// Tiny test runner (no dependencies):  TEST(Name) { CHECK(condition); }
#include <cstdio>
#include <vector>

namespace TestFramework {

struct Case { const char* name; void (*fn)(); };

inline std::vector<Case>& Cases() { static std::vector<Case> cases; return cases; }
inline int& Failures() { static int failures = 0; return failures; }

struct Registrar {
    Registrar(const char* name, void (*fn)()) { Cases().push_back({ name, fn }); }
};

} // namespace TestFramework

#define TEST(name)                                                                   \
    static void name();                                                              \
    static ::TestFramework::Registrar registrar_##name(#name, &name);                \
    static void name()

#define CHECK(expr)                                                                  \
    do {                                                                             \
        if (!(expr)) {                                                               \
            ++::TestFramework::Failures();                                           \
            std::fprintf(stderr, "    FAILED %s:%d: %s\n", __FILE__, __LINE__, #expr); \
        }                                                                            \
    } while (0)