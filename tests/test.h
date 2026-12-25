// Shared by the tests
#ifndef LUNETTE_TEST_H
#define LUNETTE_TEST_H

#include <stdio.h>
#include <windows.h>

#include <psapi.h> // Needs windows.h

#if defined(__SANITIZE_ADDRESS__) || __has_feature(address_sanitizer)
constexpr bool HAS_ASAN = true;
#else
constexpr bool HAS_ASAN = false;
#endif

static int g_failures;

static inline void check(bool ok, const char *what, const char *detail) {
    g_failures += !ok;
    printf("%s  %s%s%s\n", ok ? "PASS" : "FAIL", what, ok ? "" : ": ", ok ? "" : detail);
}

static inline size_t private_bytes(void) {
    PROCESS_MEMORY_COUNTERS_EX memory = { .cb = sizeof(memory) };
    GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&memory, sizeof(memory));
    return memory.PrivateUsage;
}

static inline int test_end(void) {
    printf("%s\n", g_failures == 0 ? "OK" : "FAILED");
    return g_failures != 0;
}

#endif
