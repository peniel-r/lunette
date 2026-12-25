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

// Whether memory grows while something is repeated. Single moments differ by the 500 KB of one block of the heap, so
// this compares the lowest values of the second and the last quarter
typedef struct {
    size_t early, late;
} Growth;

static inline void growth_note(Growth *growth, int i, int count) {
    size_t *lowest = i / (count / 4) == 1 ? &growth->early : i / (count / 4) == 3 ? &growth->late : nullptr;
    if (lowest != nullptr && i % 10 == 0) {
        size_t now = private_bytes();
        *lowest    = *lowest == 0 || now < *lowest ? now : *lowest;
    }
}

static inline void growth_check(const Growth *growth, bool ok, int count, const char *what) {
    long long kb = ((long long)growth->late - (long long)growth->early) / 1024;
    char      text[100];
    snprintf(text, sizeof(text), "%d %s leave nothing behind (%lld KB)", count, what, kb);
    check(ok && (kb < 256 || HAS_ASAN), text, "they do"); // AddressSanitizer keeps what was freed
}

static inline int test_end(void) {
    printf("%s\n", g_failures == 0 ? "OK" : "FAILED");
    return g_failures != 0;
}

#endif
