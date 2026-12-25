// Files and folders. Paths are UTF-8, with / or \ between the names. What is found or read stays in the arena.
#ifndef LUNETTE_FILE_H
#define LUNETTE_FILE_H

#include "base/arena.h"
#include "base/error.h"
#include "base/text.h"

// With \\ between the names. nullptr on failure
const char *file_full_path(Arena *arena, const char *path, Error *error);

// Reads a whole file of at most `max` bytes
[[nodiscard]] bool file_read(Arena *arena, const char *path, size_t max, Text *text, Error *error);

// The files in a folder and below it whose names end with `ending`: paths from there with / between the names, sorted.
// Leaves out what starts with a dot, and does not follow links. More than `max` files are an error
[[nodiscard]] bool file_find(Arena *arena, const char *folder, const char *ending, size_t max,
                             const char *const **paths, size_t *count, Error *error);

#endif
