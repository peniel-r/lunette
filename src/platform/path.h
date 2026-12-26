// Paths as apps write them: "documents/notes.txt", "data/settings.json" or "C:/tools". They start with a drive, a
// server, or the name of a folder that Windows knows, so they never depend on a current folder.
#ifndef LUNETTE_PATH_H
#define LUNETTE_PATH_H

#include "base/arena.h"
#include "base/error.h"
#include "base/text.h"

#include <wchar.h>

typedef struct {
    const char *app_name;    // For "data", where the app keeps its own files
    const char *app_folder;  // For "app". nullptr: there is none
    const char *data_folder; // For "data", and it exists. nullptr: one with the name of the app
} PathBase;

// Whether it is well written. Asks nothing from Windows
[[nodiscard]] bool path_check(Text path, Error *error);
// As Windows takes it: \\?\C:\..., which has no limit of 260 characters, and in which nothing is replaced any more.
// nullptr on failure
wchar_t *path_expand(Arena *arena, const PathBase *base, Text path, Error *error);
// "C:\..." of an expanded path, for other programs. `data` is nullptr without memory
Text path_plain(Arena *arena, const wchar_t *path);
// The path of an open file, without links. nullptr on failure
wchar_t *path_of_file(Arena *arena, void *file, Error *error);
// Also when they are the same. Both are expanded
bool path_is_inside(const wchar_t *path, const wchar_t *folder);

#endif
