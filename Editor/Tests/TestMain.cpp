#include "Tests/TestFramework.h"

int main() {
    int run = 0;
    for (const auto& c : TestFramework::Cases()) {
        const int before = TestFramework::Failures();
        std::printf("[ RUN  ] %s\n", c.name);
        c.fn();
        std::printf("[ %s ] %s\n", TestFramework::Failures() == before ? " OK " : "FAIL", c.name);
        ++run;
    }
    std::printf("\n%d tests, %d failed checks\n", run, TestFramework::Failures());
    return TestFramework::Failures() == 0 ? 0 : 1;
}