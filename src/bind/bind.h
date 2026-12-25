// Gives the functions of modules to Lua, with every check that their descriptions ask for
#ifndef LUNETTE_BIND_H
#define LUNETTE_BIND_H

#include "bind/host.h"
#include "kernel/module.h"

// Each module becomes a global table. The app must outlive the host
[[nodiscard]] bool bind_modules(Host *host, App *app, const Module *const *modules, size_t count, Error *error);

// host_call for everything that may use modules: frees their temporary memory, also after an error
[[nodiscard]] HostStatus bind_call(lua_State *L, App *app, const char *what, int arguments, int results);

#endif
