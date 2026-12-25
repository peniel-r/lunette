// What belongs to one running app. Closing it frees everything that its scripts left open.
#ifndef LUNETTE_APP_H
#define LUNETTE_APP_H

#include "base/arena.h"
#include "kernel/handle.h"
#include "kernel/loop.h"

typedef struct {
    const char        *name;
    const char *const *capabilities; // What the app may do. The caller keeps the list
    size_t             capability_count;
    Arena              call;               // Temporary memory of the current call from Lua
    Loop              *loop;               // What it waits for
    Handles            handles;            // Its objects
    size_t             memory, memory_max; // Held by its objects, outside of Lua
} App;

// app_close is needed also when this fails
[[nodiscard]] bool app_open(App *app, const char *name, const char *const *capabilities, size_t capability_count);
void               app_close(App *app); // Close the Lua host first: finalizers of scripts may still use objects

bool app_may(const App *app, const char *capability); // nullptr: needs none

// Memory of an object, zeroed, which counts towards the limit of the app. nullptr if that is reached
[[nodiscard]] void *app_allocate(App *app, size_t size);
void                app_free(App *app, void *block, size_t size);

#endif
