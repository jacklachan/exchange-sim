// Tiny single-header test framework (written in-repo instead of vendoring Catch2/doctest,
// so the build needs no downloads). Usage:
//   TEST_CASE("name") { CHECK(a == b); REQUIRE(ptr != nullptr); CHECK_EQ(x, 42); }
// Define TEST_MAIN in exactly one .cpp to get main(). Run with an optional substring filter.
#pragma once
#include <chrono>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>

namespace tf {

struct TestCase { const char* name; void (*fn)(); };

inline std::vector<TestCase>& registry() { static std::vector<TestCase> r; return r; }
inline long long& checks() { static long long n = 0; return n; }
inline int& failuresInTest() { static int n = 0; return n; }

struct RequireFailed {};  // thrown by REQUIRE to abort the current test only

struct Registrar {
    Registrar(const char* name, void (*fn)()) { registry().push_back({name, fn}); }
};

inline void fail(const char* file, int line, const std::string& what) {
    ++failuresInTest();
    if (failuresInTest() <= 10) std::printf("    FAIL %s:%d: %s\n", file, line, what.c_str());
}

template <class T>
void show(std::ostringstream& os, const T& v) {
    if constexpr (std::is_enum_v<T>) os << +static_cast<std::underlying_type_t<T>>(v);
    else if constexpr (std::is_arithmetic_v<T>) os << +v;
    else if constexpr (requires { os << v; }) os << v;
    else os << "?";
}

template <class A, class B>
std::string showPair(const A& a, const B& b) {
    std::ostringstream os;
    os << " (";
    show(os, a);
    os << " vs ";
    show(os, b);
    os << ")";
    return os.str();
}

inline int runAll(int argc, char** argv) {
    const char* filter = argc > 1 ? argv[1] : nullptr;
    int passed = 0, failed = 0;
    auto t0 = std::chrono::steady_clock::now();
    for (auto& tc : registry()) {
        if (filter && !std::strstr(tc.name, filter)) continue;
        failuresInTest() = 0;
        auto s = std::chrono::steady_clock::now();
        try {
            tc.fn();
        } catch (RequireFailed&) {
        } catch (std::exception& e) {
            fail(tc.name, 0, std::string("uncaught exception: ") + e.what());
        }
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s).count();
        bool ok = failuresInTest() == 0;
        std::printf("[%s] %-60s %9.1f ms\n", ok ? " OK " : "FAIL", tc.name, ms);
        std::fflush(stdout);
        (ok ? passed : failed)++;
    }
    double total = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("\n%d passed, %d failed, %lld checks, %.2f s\n", passed, failed, checks(), total);
    return failed == 0 && passed > 0 ? 0 : 1;
}

}  // namespace tf

#define TF_CAT2(a, b) a##b
#define TF_CAT(a, b) TF_CAT2(a, b)
#define TEST_CASE(name)                                                   \
    static void TF_CAT(tf_test_, __LINE__)();                             \
    static ::tf::Registrar TF_CAT(tf_reg_, __LINE__)(name, &TF_CAT(tf_test_, __LINE__)); \
    static void TF_CAT(tf_test_, __LINE__)()

#define CHECK(cond) \
    do { ++::tf::checks(); if (!(cond)) ::tf::fail(__FILE__, __LINE__, #cond); } while (0)
#define REQUIRE(cond) \
    do { ++::tf::checks(); if (!(cond)) { ::tf::fail(__FILE__, __LINE__, #cond); throw ::tf::RequireFailed{}; } } while (0)
#define CHECK_EQ(a, b)                                                                      \
    do { ++::tf::checks(); auto&& tf_a = (a); auto&& tf_b = (b);                            \
         if (!(tf_a == tf_b)) ::tf::fail(__FILE__, __LINE__, std::string(#a " == " #b) + ::tf::showPair(tf_a, tf_b)); } while (0)
#define REQUIRE_EQ(a, b)                                                                    \
    do { ++::tf::checks(); auto&& tf_a = (a); auto&& tf_b = (b);                            \
         if (!(tf_a == tf_b)) { ::tf::fail(__FILE__, __LINE__, std::string(#a " == " #b) + ::tf::showPair(tf_a, tf_b)); throw ::tf::RequireFailed{}; } } while (0)

#ifdef TEST_MAIN
int main(int argc, char** argv) { return ::tf::runAll(argc, argv); }
#endif
