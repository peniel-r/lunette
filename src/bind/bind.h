// Gives the functions of modules to Lua, with every check that their descriptions ask for
#ifndef LUNETTE_BIND_H
#define LUNETTE_BIND_H

#include "bind/host.h"
#include "bind/scheduler.h"
#include "kernel/module.h"

// Each module becomes a global table of the scheduler's host
[[nodiscard]] bool bind_modules(Scheduler *scheduler, const Module *const *modules, size_t count, Error *error);

// host_call for everything that may use modules: frees their temporary memory, also after an error. Functions that wait
// fail in it. Tasks do not need this
[[nodiscard]] HostStatus bind_call(lua_State *L, App *app, const char *what, int arguments, int results);

// Starts a task for each event that modules have posted
void bind_start_events(Scheduler *scheduler);

// What a function returns after nil
void bind_push_error(lua_State *L, const Error *error);

#endif
