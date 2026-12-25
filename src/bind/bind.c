#include "bind/bind.h"

#include <lauxlib.h>
#include <stdio.h>
#include <string.h>

static const char ERROR_TYPE[] = "lunette.Error"; // Its address is the key of the metatable in the registry

// One function, as Lua holds it
typedef struct {
    App            *app;
    const Function *function;
    Signature       signature;
    const void     *metatables[PARAMETERS_MAX]; // Of parameters that are objects
    bool            allowed;                    // An app cannot gain capabilities while it runs
    char            name[40];
} Binding;

// ---- From C to Lua

static int error_to_text(lua_State *L) {
    lua_getfield(L, 1, "op");
    lua_getfield(L, 1, "message");
    lua_getfield(L, 1, "code");
    lua_pushfstring(L, "%s: %s (%s)", luaL_tolstring(L, 2, nullptr), luaL_tolstring(L, 3, nullptr),
                    luaL_tolstring(L, 4, nullptr));
    return 1;
}

static void push_error(lua_State *L, const Error *error) {
    lua_createtable(L, 0, 4);
    lua_pushstring(L, error->code);
    lua_setfield(L, -2, "code");
    lua_pushstring(L, error->op);
    lua_setfield(L, -2, "op");
    lua_pushstring(L, error->message);
    lua_setfield(L, -2, "message");
    lua_pushinteger(L, error->os);
    lua_setfield(L, -2, "os");
    lua_rawgetp(L, LUA_REGISTRYINDEX, ERROR_TYPE);
    lua_setmetatable(L, -2);
}

static bool matches(const Parameter *declared, ValueKind kind) {
    return kind == declared->kind || (kind == VALUE_NONE && declared->optional) ||
           (kind == VALUE_INTEGER && declared->kind == VALUE_NUMBER) ||
           (kind == VALUE_BLOCK && declared->kind == VALUE_TEXT);
}

static void push_value(lua_State *L, const Parameter *declared, const Value *value) {
    switch (value->kind) {
        case VALUE_NONE:
            lua_pushnil(L);
            break;
        case VALUE_BOOLEAN:
            lua_pushboolean(L, value->boolean);
            break;
        case VALUE_INTEGER:
            lua_pushinteger(L, value->integer);
            break;
        case VALUE_NUMBER:
            lua_pushnumber(L, value->number);
            break;
        case VALUE_TEXT:
            lua_pushlstring(L, value->text.data, value->text.length);
            break;
        case VALUE_BLOCK:
            host_push_block(L, (char *)value->text.data, value->text.length);
            break;
        case VALUE_OBJECT:
            // If there is no memory for this, the object stays with the app until that closes
            *(Handle *)lua_newuserdatauv(L, sizeof(Handle), 0) = value->handle;
            lua_rawgetp(L, LUA_REGISTRYINDEX, declared->type);
            lua_setmetatable(L, -2);
            break;
    }
}

// ---- From Lua to C

// nullptr if it is not an object of this type, open or closed
static const Handle *to_handle(lua_State *L, int index, const void *metatable) {
    const Handle *handle = lua_touserdata(L, index);
    if (handle == nullptr || !lua_getmetatable(L, index)) {
        return nullptr;
    }
    bool same = lua_topointer(L, -1) == metatable;
    lua_pop(L, 1);
    return same ? handle : nullptr;
}

// The registry keeps it alive, so its address stays valid
static const void *metatable_of(lua_State *L, const ObjectType *type) {
    lua_rawgetp(L, LUA_REGISTRYINDEX, type);
    const void *metatable = lua_topointer(L, -1);
    lua_pop(L, 1);
    return metatable;
}

// Strict: Lua itself would take "10" for a number and 10 for a text
static bool read_argument(lua_State *L, int index, const Binding *binding, Value *value) {
    const Parameter *parameter = &binding->signature.parameters[index - 1];
    int              type = lua_type(L, index), ok = 0;
    if (type == LUA_TNIL || type == LUA_TNONE) {
        value->kind = VALUE_NONE;
        return parameter->optional;
    }
    value->kind = parameter->kind;
    switch (parameter->kind) {
        case VALUE_BOOLEAN:
            ok             = type == LUA_TBOOLEAN;
            value->boolean = lua_toboolean(L, index);
            break;
        case VALUE_INTEGER:
            value->integer = type == LUA_TNUMBER ? lua_tointegerx(L, index, &ok) : 0;
            break;
        case VALUE_NUMBER:
            value->number = type == LUA_TNUMBER ? lua_tonumberx(L, index, &ok) : 0;
            break;
        case VALUE_TEXT:
            ok = type == LUA_TSTRING;
            if (ok) {
                value->text.data = lua_tolstring(L, index, &value->text.length);
            }
            break;
        case VALUE_OBJECT: {
            const Handle *handle = to_handle(L, index, binding->metatables[index - 1]);
            value->object = handle != nullptr ? handles_get(&binding->app->handles, *handle, parameter->type) : nullptr;
            ok            = value->object != nullptr;
            break;
        }
        case VALUE_NONE:
        case VALUE_BLOCK:
            break;
    }
    return ok;
}

static int raise_argument(lua_State *L, int index, const Binding *binding) {
    const Parameter *parameter = &binding->signature.parameters[index - 1];
    if (parameter->kind == VALUE_OBJECT && to_handle(L, index, binding->metatables[index - 1]) != nullptr) {
        return luaL_argerror(L, index, "it is closed");
    }
    const char *got = luaL_typename(L, index); // Before anything is pushed: that could end up at `index`
    if (lua_type(L, index) == LUA_TNUMBER && parameter->kind == VALUE_INTEGER) {
        got = "a number with a fraction";
    } else if (lua_type(L, index) == LUA_TUSERDATA && luaL_getmetafield(L, index, "__name") == LUA_TSTRING) {
        got = lua_tostring(L, -1);
    }
    const char *name = lua_pushlstring(L, parameter->name.data, parameter->name.length);
    return luaL_argerror(L, index,
                         lua_pushfstring(L, "%s must be %s, got %s", name, parameter_type_name(parameter), got));
}

static CallStatus run(lua_State *L, const Binding *binding, Call *call) {
    const Signature *signature = &binding->signature;
    for (int i = 0; i < signature->count; i++) {
        if (!read_argument(L, i + 1, binding, &call->arguments[i])) {
            raise_argument(L, i + 1, binding);
        }
    }
    call->result.kind = VALUE_NONE;
    return binding->function->run(call);
}

static int dispatch(lua_State *L) {
    const Binding   *binding   = lua_touserdata(L, lua_upvalueindex(1));
    const Signature *signature = &binding->signature;
    if (!binding->allowed) {
        return luaL_error(L, "%s needs the capability '%s', which this app does not have", binding->name,
                          binding->function->capability);
    }
    if (lua_gettop(L) > signature->count) {
        int self = signature->is_method ? 1 : 0;
        return luaL_error(L, "%s takes at most %d arguments, got %d", binding->name, signature->count - self,
                          lua_gettop(L) - self);
    }
    Call call;
    call.app          = binding->app;
    Arena     *arena  = &binding->app->call;
    size_t     mark   = arena->used;
    CallStatus status = run(L, binding, &call);
    if (status == CALL_FAILED && strcmp(call.error.code, "no_memory") == 0) {
        // Lua does not see the memory of objects, so garbage may hold it. Finalizers can close the arguments, which is
        // why the second attempt reads them again
        arena_reset(arena, mark);
        lua_gc(L, LUA_GCCOLLECT);
        status = run(L, binding, &call);
    }

    // Nothing of the module is open any more, so from here on Lua may raise. bind_call then resets the arena
    int results = 0;
    if (status == CALL_FAILED && signature->can_fail) {
        lua_pushnil(L);
        push_error(L, &call.error);
        results = 2;
    } else if (status != CALL_OK) {
        lua_pushfstring(L, "%s: %s", binding->name, call.error.message);
        results = -1;
    } else if (signature->result.kind == VALUE_NONE) {
        lua_pushboolean(L, 1);
        results = signature->can_fail ? 1 : 0;
    } else if (matches(&signature->result, call.result.kind)) {
        push_value(L, &signature->result, &call.result);
        results = 1;
    } else {
        lua_pushfstring(L, "%s returned something else than its description says", binding->name);
        results = -1;
    }
    arena_reset(arena, mark);
    if (results < 0) {
        luaL_where(L, 1);
        lua_insert(L, -2);
        lua_concat(L, 2);
        return lua_error(L);
    }
    return results;
}
// ---- Setting up

// close, __close and __gc of every object. Upvalues: app, type
static int close_object(lua_State *L) {
    App              *app    = lua_touserdata(L, lua_upvalueindex(1));
    const ObjectType *type   = lua_touserdata(L, lua_upvalueindex(2));
    const Handle     *handle = to_handle(L, 1, metatable_of(L, type));
    luaL_argexpected(L, handle != nullptr, 1, type->name);
    handles_close(&app->handles, *handle);
    return 0;
}

static int object_to_text(lua_State *L) {
    const ObjectType *type   = lua_touserdata(L, lua_upvalueindex(2));
    const App        *app    = lua_touserdata(L, lua_upvalueindex(1));
    const Handle     *handle = to_handle(L, 1, metatable_of(L, type));
    luaL_argexpected(L, handle != nullptr, 1, type->name);
    lua_pushfstring(L, handles_get(&app->handles, *handle, type) != nullptr ? "%s %d" : "%s %d (closed)", type->name,
                    (int)handle->index);
    return 1;
}

static void add_type_function(lua_State *L, App *app, const ObjectType *type, const char *name,
                              lua_CFunction function) {
    lua_pushlightuserdata(L, app);
    lua_pushlightuserdata(L, (void *)type);
    lua_pushcclosure(L, function, 2);
    lua_setfield(L, -2, name);
}

static void create_type(lua_State *L, App *app, const ObjectType *type) {
    lua_newtable(L);
    lua_newtable(L); // Its methods
    add_type_function(L, app, type, "close", close_object);
    lua_setfield(L, -2, "__index");
    add_type_function(L, app, type, "__close", close_object);
    add_type_function(L, app, type, "__gc", close_object);
    add_type_function(L, app, type, "__tostring", object_to_text);
    lua_pushstring(L, type->name);
    lua_setfield(L, -2, "__name");
    lua_pushstring(L, type->name); // Instead of the metatable, which scripts must not change
    lua_setfield(L, -2, "__metatable");
    lua_rawsetp(L, LUA_REGISTRYINDEX, type);
}

typedef struct {
    App                 *app;
    const Module *const *modules;
    size_t               count;
    Error               *error;
    bool                 ok;
} Setup;

// The table of the module is on top
static bool add_function(lua_State *L, const Setup *setup, const Module *module, const Function *function) {
    Binding *binding = lua_newuserdatauv(L, sizeof(*binding), 0);
    *binding =
        (Binding){ .app = setup->app, .function = function, .allowed = app_may(setup->app, function->capability) };
    const Signature *signature = &binding->signature;
    if (!signature_parse(module, function, &binding->signature, setup->error)) {
        return false;
    }
    for (int i = 0; i < signature->count; i++) {
        if (signature->parameters[i].kind == VALUE_OBJECT) {
            binding->metatables[i] = metatable_of(L, signature->parameters[i].type);
        }
    }
    snprintf(binding->name, sizeof(binding->name), signature->is_method ? "%.0s%s" : "%s.%s", module->name,
             function->name);
    lua_pushcclosure(L, dispatch, 1);
    if (signature->is_method) {
        lua_rawgetp(L, LUA_REGISTRYINDEX, signature->parameters[0].type);
        lua_getfield(L, -1, "__index");
        lua_remove(L, -2);
    } else {
        lua_pushvalue(L, -2);
    }
    lua_pushlstring(L, signature->name.data, signature->name.length);
    bool is_new = lua_rawget(L, -2) == LUA_TNIL;
    lua_pop(L, 1);
    if (!is_new) {
        return error_set(setup->error, "invalid", "describe", "%s is described twice", binding->name);
    }
    lua_pushlstring(L, signature->name.data, signature->name.length);
    lua_pushvalue(L, -3);
    lua_rawset(L, -3);
    lua_pop(L, 2);
    return true;
}

static int set_up(lua_State *L) {
    Setup *setup = lua_touserdata(L, 1);
    lua_newtable(L);
    lua_pushcfunction(L, error_to_text);
    lua_setfield(L, -2, "__tostring");
    lua_pushliteral(L, "Error");
    lua_setfield(L, -2, "__name");
    lua_rawsetp(L, LUA_REGISTRYINDEX, ERROR_TYPE);
    for (size_t i = 0; i < setup->count; i++) {
        const Module *module = setup->modules[i];
        for (const ObjectType *const *type = module->types; type != nullptr && *type != nullptr; type++) {
            create_type(L, setup->app, *type);
        }
        lua_newtable(L);
        for (size_t j = 0; j < module->function_count; j++) {
            if (!add_function(L, setup, module, &module->functions[j])) {
                return 0;
            }
        }
        lua_setglobal(L, module->name);
    }
    setup->ok = true;
    return 0;
}

bool bind_modules(Host *host, App *app, const Module *const *modules, size_t count, Error *error) {
    Setup      setup = { .app = app, .modules = modules, .count = count, .error = error };
    lua_State *L     = host_state(host);
    lua_pushcfunction(L, set_up);
    lua_pushlightuserdata(L, &setup);
    if (host_call(L, "setting up modules", 1, 0) != HOST_OK) {
        return error_set(error, "failed", "set up", "%s", host_error(host));
    }
    return setup.ok;
}

HostStatus bind_call(lua_State *L, App *app, const char *what, int arguments, int results) {
    size_t     mark   = app->call.used;
    HostStatus status = host_call(L, what, arguments, results);
    arena_reset(&app->call, mark);
    return status;
}
