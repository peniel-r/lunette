// Memory that is freed all at once. Reserves address space and commits it as it grows, so pointers stay valid.
#ifndef LUNETTE_ARENA_H
#define LUNETTE_ARENA_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *base;
    size_t   used, committed, reserved;
} Arena;

[[nodiscard]] bool arena_create(Arena *arena, size_t reserve);
void               arena_destroy(Arena *arena); // A zeroed arena is fine

// Zeroed memory, or nullptr when the arena is full. `align` is a power of two up to 4096
[[nodiscard]] void *arena_push(Arena *arena, size_t size, size_t align);

// Frees everything since `mark`, which was `arena->used` at that time
void arena_reset(Arena *arena, size_t mark);

#endif
