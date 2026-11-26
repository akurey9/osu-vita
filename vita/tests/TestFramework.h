#pragma once
// Minimal dependency-free test harness (no network fetch of doctest/Catch2 needed).

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace odvtest {

struct TestCase {
    const char* name;
    std::function<void()> fn;
};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> r;
    return r;
}

inline int& failures() {
    static int f = 0;
    return f;
}

inline std::string& resourceDir() {
    static std::string d;
    return d;
}

inline std::string beatmapPath(const std::string& name) { return resourceDir() + "/beatmaps/" + name + ".osu"; }

struct Registrar {
    Registrar(const char* name, std::function<void()> fn) { registry().push_back({name, std::move(fn)}); }
};

inline void fail(const char* file, int line, const std::string& msg) {
    ++failures();
    std::printf("    FAILED %s:%d: %s\n", file, line, msg.c_str());
}

} // namespace odvtest

#define ODV_CAT2(a, b) a##b
#define ODV_CAT(a, b) ODV_CAT2(a, b)

#define TEST_CASE(name)                                                                     \
    static void ODV_CAT(odv_test_fn_, __LINE__)();                                          \
    static odvtest::Registrar ODV_CAT(odv_test_reg_, __LINE__)(name, ODV_CAT(odv_test_fn_, __LINE__)); \
    static void ODV_CAT(odv_test_fn_, __LINE__)()

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) odvtest::fail(__FILE__, __LINE__, "CHECK(" #cond ")"); \
    } while (0)

#define CHECK_EQ(expected, actual)                                                                    \
    do {                                                                                              \
        auto&& odv_e = (expected);                                                                    \
        auto&& odv_a = (actual);                                                                      \
        if (!(odv_e == odv_a)) odvtest::fail(__FILE__, __LINE__, "CHECK_EQ(" #expected ", " #actual ")"); \
    } while (0)

#define CHECK_NEAR(expected, actual, tol)                                                                    \
    do {                                                                                                     \
        double odv_e = static_cast<double>(expected);                                                        \
        double odv_a = static_cast<double>(actual);                                                          \
        if (!(std::fabs(odv_e - odv_a) <= static_cast<double>(tol))) {                                        \
            char odv_buf[256];                                                                               \
            std::snprintf(odv_buf, sizeof(odv_buf), "CHECK_NEAR(" #expected ", " #actual "): %.9g vs %.9g", \
                          odv_e, odv_a);                                                                     \
            odvtest::fail(__FILE__, __LINE__, odv_buf);                                                      \
        }                                                                                                    \
    } while (0)

#define REQUIRE(cond)                                                                \
    do {                                                                             \
        if (!(cond)) {                                                               \
            odvtest::fail(__FILE__, __LINE__, "REQUIRE(" #cond ")");                 \
            return;                                                                  \
        }                                                                            \
    } while (0)
