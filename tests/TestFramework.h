#pragma once

// A deliberately tiny test harness: plain C++, no dependencies.

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace test
{

struct Case { std::string name; std::function<void()> run; };

inline std::vector<Case>& registry() { static std::vector<Case> cases; return cases; }
inline int& failures() { static int count = 0; return count; }

struct Registrar
{
    Registrar (const char* name, std::function<void()> fn) { registry().push_back ({ name, std::move (fn) }); }
};

struct AbortCase {};

inline void report (bool ok, const char* expr, const char* file, int line, const std::string& detail = {})
{
    if (ok) return;
    ++failures();
    std::printf ("    FAILED %s:%d: %s %s\n", file, line, expr, detail.c_str());
}

} // namespace test

#define TEST_CONCAT2(a, b) a##b
#define TEST_CONCAT(a, b) TEST_CONCAT2 (a, b)

#define TEST_CASE(name) \
    static void TEST_CONCAT (testCase, __LINE__)(); \
    static test::Registrar TEST_CONCAT (testRegistrar, __LINE__) (name, TEST_CONCAT (testCase, __LINE__)); \
    static void TEST_CONCAT (testCase, __LINE__)()

#define CHECK(expr) test::report (static_cast<bool> (expr), #expr, __FILE__, __LINE__)

#define REQUIRE(expr) \
    do { if (! static_cast<bool> (expr)) { test::report (false, #expr, __FILE__, __LINE__); throw test::AbortCase(); } } while (false)

#define CHECK_NEAR(a, b, tolerance) \
    test::report (std::fabs ((double) (a) - (double) (b)) <= (double) (tolerance), #a " ~= " #b, __FILE__, __LINE__, \
                  "(" + std::to_string ((double) (a)) + " vs " + std::to_string ((double) (b)) + ")")
