// Runs Lua with a cap on memory and two limits on time.
//
// A call that passes the soft limit gets an error, which no `pcall` in Lua can hold up. A call that passes the hard
// limit ends the process: some code cannot be stopped from inside, such as finalizers and slow patterns.
// A host belongs to the thread that created it.
#ifndef LUNETTE_HOST_H
#define LUNETTE_HOST_H

#include <lua.h>
#include <stddef.h>
#include <stdint.h>

typedef struct Host Host;

typedef struct {
    size_t   memory_max; // In bytes, for everything that Lua allocates
    uint32_t soft_ms, hard_ms;
} HostLimits;

typedef enum {
    HOST_OK,
    HOST_ERROR,
    HOST_MEMORY,
    HOST_TIMEOUT,
} HostStatus;

constexpr unsigned HOST_EXIT_HUNG = 121; // Exit code of a process that passed the hard limit

// nullptr if memory, a thread or an event is missing
Host *host_create(const HostLimits *limits);
// Runs the finalizers that are left, under the hard limit. nullptr is fine
void host_destroy(Host *host);

lua_State *host_state(Host *host);
Host      *host_of(lua_State *L);
size_t     host_memory(const Host *host);

// Compiles text (never bytecode) and pushes the function. `name` as for luaL_loadbuffer: "@main.lua"
[[nodiscard]] HostStatus host_load(lua_State *L, const char *name, const char *text, size_t length);

// Like lua_pcall, with a new time limit. Within another host_call the limit of the outer one goes on.
// Call every handler through its own host_call, or a slow one also stops those after it.
// `what` names the call in messages and must live as long as the call. Pushes nothing on failure.
[[nodiscard]] HostStatus host_call(lua_State *L, const char *what, int arguments, int results);

// Pushes text without copying it. `block` comes from malloc and has a zero after `length` bytes. Lua owns it from now
// on, also if this raises, and it counts towards the memory limit. For C functions that Lua calls
void host_push_block(lua_State *L, char *block, size_t length);

// What went wrong in the last call that failed, with a traceback. Valid until the next one
const char *host_error(const Host *host);

#endif
