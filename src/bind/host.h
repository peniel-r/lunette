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

typedef enum {
    HOST_FINISHED, // Its results are on its stack
    HOST_WAITS,    // host_wait was called, by the coroutine or by one that it resumed
    HOST_YIELDED,  // The script called coroutine.yield where nobody is there to receive it
} HostRest;

// Goes on with a coroutine, with new limits, not within another call. After an error, closes it and leaves the error on
// its stack. After HOST_TIMEOUT it must not be used any more
[[nodiscard]] HostStatus host_resume(Host *host, lua_State *coroutine, const char *what, int arguments, HostRest *rest);
// Whether every function that called this one can be suspended, up to host_resume
bool host_can_wait(lua_State *L);
// `return host_wait(...)` suspends everything up to host_resume, and then goes on with `next`
int host_wait(lua_State *L, lua_KContext context, lua_KFunction next);
// Runs what is left of its __close handlers. False, with the error on its stack, if one failed
bool host_close_coroutine(lua_State *L, lua_State *coroutine);
// Sets host_error to the message, with the place where the coroutine is
void host_blame(Host *host, lua_State *coroutine, const char *message);

// Pushes text without copying it. `block` comes from malloc and has a zero after `length` bytes. Lua owns it from now
// on, also if this raises, and it counts towards the memory limit. For C functions that Lua calls
void host_push_block(lua_State *L, char *block, size_t length);

// What went wrong in the last call that failed, with a traceback. Valid until the next one
const char *host_error(const Host *host);

#endif
