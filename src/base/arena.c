#include "base/arena.h"

#include <assert.h>
#include <stdckdint.h>
#include <string.h>
#include <windows.h>

// AddressSanitizer cannot see where one block of an arena ends, so it is told: unused memory is off limits, and there
// is a gap after each block
#if __has_feature(address_sanitizer)
#include <sanitizer/asan_interface.h>
constexpr size_t GAP = 16;
#else
constexpr size_t GAP = 0;
#define ASAN_POISON_MEMORY_REGION(address, size) ((void)(address), (void)(size))
#define ASAN_UNPOISON_MEMORY_REGION(address, size) ((void)(address), (void)(size))
#endif

constexpr size_t STEP = 64 * 1024; // Commits at least this much

bool arena_create(Arena *arena, size_t reserve) {
    size_t rounded;
    *arena = (Arena){};
    if (ckd_add(&rounded, reserve, STEP - 1)) {
        return false;
    }
    rounded -= rounded % STEP;
    arena->base     = VirtualAlloc(nullptr, rounded, MEM_RESERVE, PAGE_NOACCESS);
    arena->reserved = arena->base != nullptr ? rounded : 0;
    return arena->base != nullptr;
}

void arena_destroy(Arena *arena) {
    if (arena->base != nullptr) {
        ASAN_UNPOISON_MEMORY_REGION(arena->base, arena->committed);
        VirtualFree(arena->base, 0, MEM_RELEASE);
    }
    *arena = (Arena){};
}

void *arena_push(Arena *arena, size_t size, size_t align) {
    assert(align > 0 && align <= 4096 && (align & (align - 1)) == 0);
    size_t start = (arena->used + align - 1) & ~(align - 1); // Cannot overflow: `used` is far below SIZE_MAX
    size_t end, with_gap;
    if (ckd_add(&end, start, size) || ckd_add(&with_gap, end, GAP) || with_gap > arena->reserved) {
        return nullptr;
    }
    if (with_gap > arena->committed) {
        size_t target = with_gap + (STEP - with_gap % STEP) % STEP; // `reserved` is a multiple of STEP
        if (VirtualAlloc(arena->base + arena->committed, target - arena->committed, MEM_COMMIT, PAGE_READWRITE) ==
            nullptr) {
            return nullptr;
        }
        ASAN_POISON_MEMORY_REGION(arena->base + arena->committed, target - arena->committed);
        arena->committed = target;
    }
    arena->used = with_gap;
    ASAN_UNPOISON_MEMORY_REGION(arena->base + start, size);
    return memset(arena->base + start, 0, size);
}

void arena_reset(Arena *arena, size_t mark) {
    assert(mark <= arena->used);
    if (arena->base != nullptr) {
        ASAN_POISON_MEMORY_REGION(arena->base + mark, arena->used - mark);
    }
    arena->used = mark;
}
