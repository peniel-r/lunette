#include "bind/require.h"

#include <lauxlib.h>
#include <string.h>

// Whether the file runs further down the stack. Asking the stack is right also after an error, unlike a note of our own
static bool is_running(lua_State *L, const char *chunk) {
    lua_Debug info;
    bool      found = false;
    for (int level = 1; !found && lua_getstack(L, level, &info); level++) {
        lua_getinfo(L, "S", &info);
        found = strcmp(info.what, "main") == 0 && strcmp(info.source, chunk) == 0;
    }
    return found;
}

// Upvalue: the app
static int l_require(lua_State *L) {
    const App *app = lua_touserdata(L, lua_upvalueindex(1));
    Text       name;
    luaL_checktype(L, 1, LUA_TSTRING);
    lua_settop(L, 1);
    name.data            = lua_tolstring(L, 1, &name.length);
    const Source *source = package_find(app->package, name);
    if (source == nullptr) {
        return luaL_error(L, "the app has no file %s.lua", luaL_gsub(L, name.data, ".", "/"));
    }
    if (lua_rawgetp(L, LUA_REGISTRYINDEX, source) != LUA_TNIL) {
        return 1;
    }
    const char *chunk = lua_pushfstring(L, "@%s", source->path);
    if (is_running(L, chunk)) {
        return luaL_error(L, "%s needs itself, perhaps by way of others", source->path);
    }
    if (luaL_loadbufferx(L, source->text.data, source->text.length, chunk, "t") != LUA_OK) {
        return lua_error(L);
    }
    lua_pushvalue(L, 1);
    // Not lua_callk: if the file could wait, other tasks could require it when it is only half done
    lua_call(L, 1, 1);
    if (lua_isnil(L, -1)) {
        lua_pushboolean(L, true);
    }
    lua_pushvalue(L, -1);
    lua_rawsetp(L, LUA_REGISTRYINDEX, source);
    return 1;
}

void require_open(lua_State *L, const App *app) {
    lua_pushlightuserdata(L, (void *)app);
    lua_pushcclosure(L, l_require, 1);
    lua_setglobal(L, "require");
}
