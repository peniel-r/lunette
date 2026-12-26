// What belongs to one running app. Closing it frees everything that its scripts left open.
#ifndef LUNETTE_APP_H
#define LUNETTE_APP_H

#include "base/arena.h"
#include "kernel/event.h"
#include "kernel/handle.h"
#include "kernel/loop.h"
#include "kernel/package.h"

#include <stdatomic.h>

// What a module keeps for an app, such as its windows
typedef struct {
    size_t size;
    void (*destroy)(void *state);
} StateType;

constexpr int STATES_MAX = 7;

typedef struct App {
    const Package *package; // Its name, its files, and what it may do. The caller keeps it
    Arena          call;    // Temporary memory of the current call from Lua
    Loop          *loop;    // What it waits for
    Handles        handles; // Its objects
    Arena          kept;    // Until the app ends
    _Atomic size_t memory;  // Held by its objects and jobs, outside of Lua
    size_t         memory_max;
    uint64_t       turn;    // Changes each time that tasks have run
    Events         events;  // Functions of its scripts that modules call
    struct Remote *outside; // In an isolated app: the way to the broker. Otherwise nullptr
    uint32_t       served;  // In a broker: the process of the app
    struct {
        const StateType *type;
        void            *state;
    } states[STATES_MAX];
} App;

// app_close is needed also when this fails
[[nodiscard]] bool app_open(App *app, const Package *package);
void               app_close(App *app); // Close the Lua host first: finalizers of scripts may still use objects

bool app_may(const App *app, const char *capability); // nullptr: needs none
// What a capability covers. nullptr: the app does not have it
const Grant *app_grant(const App *app, const char *capability);

// Of a module, zeroed when it is used first. Destroyed after all objects. nullptr if there is no memory
void *app_state(App *app, const StateType *type);

// ---- On any thread

// Counts memory from elsewhere towards the limit of the app. False if that is reached
[[nodiscard]] bool app_count(App *app, size_t size);
void               app_uncount(App *app, size_t size);
// Memory of an object, zeroed, which counts as well. nullptr if there is none
[[nodiscard]] void *app_allocate(App *app, size_t size);
void                app_free(App *app, void *block, size_t size);

#endif
