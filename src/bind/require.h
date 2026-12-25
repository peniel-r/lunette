#ifndef LUNETTE_REQUIRE_H
#define LUNETTE_REQUIRE_H

#include "kernel/app.h"

#include <lua.h>

// The global function `require`, for the Lua files of the app and nothing else. "ui.mixer" runs ui/mixer.lua the first
// time, and gives what that returned from then on. Like lua_setglobal, may raise
void require_open(lua_State *L, const App *app);

#endif
