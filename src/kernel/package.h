// An app as it lies on the disk: a folder with app.toml, which says what the app may do, main.lua, and its other files.
// All Lua files are read before the app starts, so that `require` never waits for a disk.
#ifndef LUNETTE_PACKAGE_H
#define LUNETTE_PACKAGE_H

#include "base/arena.h"
#include "base/error.h"
#include "base/text.h"

typedef struct Module Module;

typedef struct {
    const char *path; // From the folder of the app, such as "ui/mixer.lua"
    Text        text;
} Source;

typedef struct {
    const char *capability;
    const Text *values; // Only these: folders, programs, whatever its module says. Each has a zero after it
    size_t      count;
    bool        is_all; // Without a limit
} Grant;

typedef struct {
    const char   *name;
    const char   *folder; // Full path, with \ between the names. nullptr if it is not on a disk
    const Grant  *grants; // What the app may do
    size_t        grant_count;
    const Source *sources;
    size_t        source_count;
} Package;

// Everything it holds lies in the arena, or is a constant of the modules. A capability that no module asks for is an
// error, because it is a typing error
[[nodiscard]] bool package_open(Package *package, Arena *arena, const char *folder, const Module *const *modules,
                                size_t count, Error *error);
// Only what app.toml says
[[nodiscard]] bool package_read_manifest(Package *package, Arena *arena, Text text, const Module *const *modules,
                                         size_t count, Error *error);
// "ui.mixer" finds "ui/mixer.lua". nullptr if there is none
const Source *package_find(const Package *package, Text name);

#endif
