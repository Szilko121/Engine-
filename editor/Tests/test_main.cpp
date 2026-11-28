#include "TestFramework.h"
#include <cstdio>

int main() {
    // Keep the runner observable even when a test triggers a CRT diagnostic.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::printf("SzTests: %zu registered test(s)\n", sztest::Registry().size());
    int total = 0, failedCases = 0;
    for (auto& c : sztest::Registry()) {
        std::printf("[ RUN  ] %s\n", c.name);
        int before = sztest::Failures();
        c.fn();
        bool ok = sztest::Failures() == before;
        std::printf("[%s] %s\n", ok ? " OK " : "FAIL", c.name);
        ++total; failedCases += ok ? 0 : 1;
    }
    std::printf("\n%d tests, %d failed\n", total, failedCases);
    return failedCases == 0 ? 0 : 1;
}
