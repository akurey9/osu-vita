#include <cstdio>
#include <exception>

#include "TestFramework.h"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: %s <path to tests/test/resources>\n", argv[0]);
        return 2;
    }
    odvtest::resourceDir() = argv[1];
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // keep output if a test crashes

    int failedCases = 0;
    for (const auto& tc : odvtest::registry()) {
        int before = odvtest::failures();
        try {
            tc.fn();
        } catch (const std::exception& e) {
            odvtest::fail(__FILE__, __LINE__, std::string("uncaught exception: ") + e.what());
        }
        bool ok = odvtest::failures() == before;
        if (!ok) ++failedCases;
        std::printf("[%s] %s\n", ok ? " OK " : "FAIL", tc.name);
    }

    std::printf("\n%zu test cases, %d failed, %d failed checks\n", odvtest::registry().size(), failedCases,
                odvtest::failures());
    return failedCases == 0 ? 0 : 1;
}
