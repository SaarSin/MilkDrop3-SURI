// mini_test.h
//
// SURI: tiny unit test helper for code that has no D3D / window dependencies.
//   TEST(Name) { CHECK(expr); }
// Every TEST registers itself; RunAllTests() prints PASS/FAIL per test and returns
// the number of failed tests (used as the process exit code). The environment variable MINI_TEST_FILTER runs only
// the tests whose name contains it (for example MINI_TEST_FILTER=E3_ unit_tests.exe).

#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct MiniTest {
    const char *name;
    void (*fn)();
    MiniTest *next;
};

inline MiniTest *&MiniTestHead() { static MiniTest *head = nullptr; return head; }
inline int &MiniTestFailures() { static int failures = 0; return failures; }

struct MiniTestRegistrar {
    MiniTestRegistrar(MiniTest *t) {
        // append so tests run in source order
        MiniTest **pp = &MiniTestHead();
        while (*pp) pp = &(*pp)->next;
        *pp = t;
    }
};

#define TEST(name) \
    static void name(); \
    static MiniTest name##_test = { #name, &name, nullptr }; \
    static MiniTestRegistrar name##_registrar(&name##_test); \
    static void name()

#define CHECK(expr) \
    do { \
        if (!(expr)) { \
            printf("  check failed: %s (%s:%d)\n", #expr, __FILE__, __LINE__); \
            MiniTestFailures()++; \
        } \
    } while (0)

inline int RunAllTests() {
    int failedTests = 0;
    const char *filter = getenv("MINI_TEST_FILTER");
    for (MiniTest *t = MiniTestHead(); t; t = t->next) {
        if (filter && *filter && !strstr(t->name, filter)) continue;
        int before = MiniTestFailures();
        t->fn();
        if (MiniTestFailures() != before) {
            printf("FAIL %s\n", t->name);
            failedTests++;
        } else {
            printf("PASS %s\n", t->name);
        }
    }
    printf("%d failed\n", failedTests);
    return failedTests;
}
