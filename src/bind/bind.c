#include "bind/bind.h"
#include "bind/json.h"
#include "bind/require.h"
#include "kernel/remote.h"

#include <lauxlib.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char ERROR_TYPE[] = "lunette.Error"; // Its address is the key of the metatable in the registry

// One function, as Lua holds it
typedef struct {
    Scheduler      *scheduler;
    const Function *function;
    Provided        provided; // Instead of function->run
    Signature       signature;
    const void     *metatables[PARAMETERS_MAX]; // Of parameters that are objects
    bool            allowed;                    // An app cannot gain capabilities while it runs
    bool            is_outside;                 // The broker runs it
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

void bind_push_error(lua_State *L, const Error *error) {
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
    return parameter_matches(declared, kind) || (kind == VALUE_BLOCK && declared->kind == VALUE_TEXT);
}

static void push_value(lua_State *L, const Parameter *declared, const Value *value);

static void push_checked(lua_State *L, const Parameter *declared, const Value *value) {
    if (!matches(declared, value->kind)) {
        luaL_error(L, "a field returned something else than its description says");
    }
    push_value(L, declared, value);
}

static void push_list(lua_State *L, const Parameter *declared, const Value *value) { // Into the table on top
    Parameter item = parameter_item(declared);
    for (size_t i = 0; i < value->list.count; i++) {
        push_checked(L, &item, &value->list.items[i]);
        lua_rawseti(L, -2, (lua_Integer)i + 1);
    }
}

static void push_table(lua_State *L, const Parameter *declared, const Value *value) {
    const Value *items  = value->list.items;
    size_t       count  = value->list.count;
    bool         is_map = value->kind == VALUE_MAP;
    if (value->kind == VALUE_RECORD) {
        lua_createtable(L, 0, declared->record->count);
        for (size_t i = 0; i < count && i < (size_t)declared->record->count; i++) {
            const Parameter *field = &declared->record->fields[i];
            if (field->is_rest && items[i].kind == VALUE_LIST) {
                push_list(L, field, &items[i]);
                continue;
            }
            lua_pushlstring(L, field->name.data, field->name.length);
            push_checked(L, field, &items[i]);
            lua_rawset(L, -3);
        }
        return;
    }
    Parameter item = parameter_item(declared);
    int       size = count < INT_MAX ? (int)count : INT_MAX;
    lua_createtable(L, is_map ? 0 : size, is_map ? size / 2 : 0);
    if (!is_map) {
        push_list(L, declared, value);
        return;
    }
    for (size_t i = 0; i < count; i += 2) {
        lua_pushlstring(L, items[i].text.data, items[i].text.length);
        push_checked(L, &item, &items[i + 1]);
        lua_rawset(L, -3);
    }
}

static void push_value(lua_State *L, const Parameter *declared, const Value *value) {
    luaL_checkstack(L, 4, "too many tables in each other");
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
        case VALUE_BLOCK: {
            char *block         = *value->block.owner;
            *value->block.owner = nullptr; // Lua has it now, also if this raises
            host_push_block(L, block, value->block.length);
            break;
        }
        case VALUE_RECORD:
        case VALUE_LIST:
        case VALUE_MAP:
            push_table(L, declared, value);
            break;
        case VALUE_OBJECT:
            // If there is no memory for this, the object stays with the app until that closes
            *(Handle *)lua_newuserdatauv(L, sizeof(Handle), 0) = value->handle;
            lua_rawgetp(L, LUA_REGISTRYINDEX, declared->type);
            lua_setmetatable(L, -2);
            break;
        case VALUE_FUNCTION:
        case VALUE_ANY:
            lua_pushnil(L); // signature_parse allows them only in functions that return by themselves
            break;
    }
}

// ---- From Lua to C

// A Handle, or the object itself if Lua owns it. nullptr if it is not of this type
static void *to_object(lua_State *L, int index, const void *metatable) {
    void *object = lua_touserdata(L, index);
    if (object == nullptr || !lua_getmetatable(L, index)) {
        return nullptr;
    }
    bool same = lua_topointer(L, -1) == metatable;
    lua_pop(L, 1);
    return same ? object : nullptr;
}

// The registry keeps it alive, so its address stays valid
static const void *metatable_of(lua_State *L, const ObjectType *type) {
    lua_rawgetp(L, LUA_REGISTRYINDEX, type);
    const void *metatable = lua_topointer(L, -1);
    lua_pop(L, 1);
    return metatable;
}

// Where a value is, for messages: options.headers.Accept
typedef struct Place {
    const struct Place *outer; // nullptr for an argument
    int                 argument, depth;
    Text                name;
    lua_Integer         index; // In a list. 0: `name` counts
} Place;

static const char *got_name(lua_State *L, int index, const Parameter *parameter) {
    if (lua_type(L, index) == LUA_TNUMBER && parameter->kind == VALUE_INTEGER) {
        return "a number with a fraction";
    }
    if (lua_type(L, index) == LUA_TUSERDATA && luaL_getmetafield(L, index, "__name") == LUA_TSTRING) {
        return lua_tostring(L, -1);
    }
    return luaL_typename(L, index);
}

static const char *push_place(lua_State *L, const Place *place) {
    if (place->outer == nullptr) {
        return lua_pushlstring(L, place->name.data, place->name.length);
    }
    const char *outer = push_place(L, place->outer);
    if (place->index != 0) {
        return lua_pushfstring(L, "%s[%I]", outer, (LUAI_UACINT)place->index);
    }
    return lua_pushfstring(L, "%s.%s", outer, lua_pushlstring(L, place->name.data, place->name.length));
}

static int raise_type(lua_State *L, int index, const Parameter *parameter, const Place *place) {
    char buffer[64];
    luaL_checkstack(L, 2 * place->depth + 8, "too many tables in each other");
    const char *got  = got_name(L, lua_absindex(L, index), parameter); // First: `index` could be the top of the stack
    const char *want = parameter_type_name(parameter, buffer);
    return luaL_argerror(L, place->argument,
                         lua_pushfstring(L, "%s must be %s, got %s", push_place(L, place), want, got));
}

static bool read_value(lua_State *L, int index, Scheduler *scheduler, const Parameter *parameter, const void *metatable,
                       Value *value, const Place *place);

// `item` is on top of the stack, and is taken away
static void read_item(lua_State *L, Scheduler *scheduler, const Parameter *parameter, Value *value,
                      const Place *place) {
    const void *metatable = parameter->kind == VALUE_OBJECT ? metatable_of(L, parameter->type) : nullptr;
    if (!read_value(L, -1, scheduler, parameter, metatable, value, place)) {
        raise_type(L, -1, parameter, place);
    }
    lua_pop(L, 1);
}

static Value *push_items(lua_State *L, const Scheduler *scheduler, size_t count) {
    Value *items = count <= SIZE_MAX / sizeof(Value)
                       ? arena_push(&scheduler->app->call, count * sizeof(Value), alignof(Value))
                       : nullptr;
    if (items == nullptr) {
        luaL_error(L, "not enough memory for the arguments");
    }
    return items;
}

static size_t count_keys(lua_State *L, int table) {
    size_t count = 0;
    for (lua_pushnil(L); lua_next(L, table) != 0; lua_pop(L, 1)) {
        count++;
    }
    return count;
}

// The field whose name is the key below the top of the stack, or -1
static int find_field(lua_State *L, const Record *record) {
    if (lua_type(L, -2) != LUA_TSTRING) {
        return -1;
    }
    Text key;
    key.data = lua_tolstring(L, -2, &key.length);
    for (int i = 0; i < record->count; i++) {
        if (text_same(key, record->fields[i].name)) {
            return record->fields[i].is_rest ? -1 : i;
        }
    }
    return -1;
}

static void read_items(lua_State *L, int table, Scheduler *scheduler, const Parameter *parameter, Value *value,
                       const Place *outer) {
    Place     place   = { outer, outer->argument, outer->depth + 1, {}, 0 };
    Parameter item    = parameter_item(parameter);
    *value            = (Value){ .kind = VALUE_LIST };
    value->list.count = (size_t)lua_rawlen(L, table);
    value->list.items = push_items(L, scheduler, value->list.count);
    for (size_t i = 0; i < value->list.count; i++) {
        place.index = (lua_Integer)i + 1;
        lua_rawgeti(L, table, place.index);
        read_item(L, scheduler, &item, &value->list.items[i], &place);
    }
}

static void read_record(lua_State *L, int table, Scheduler *scheduler, const Record *record, Value *value,
                        const Place *outer) {
    Place place              = { outer, outer->argument, outer->depth + 1, {}, 0 };
    value->list.count        = (size_t)record->count;
    value->list.items        = push_items(L, scheduler, value->list.count);
    const Parameter *last    = &record->fields[record->count - 1];
    size_t           numbers = 0;
    for (lua_pushnil(L); lua_next(L, table) != 0;) { // read_item takes the value away
        int i = find_field(L, record);
        if (last->is_rest && lua_type(L, -2) == LUA_TNUMBER) {
            numbers++;
            lua_pop(L, 1);
            continue;
        }
        if (i < 0) {
            const char *key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : luaL_typename(L, -2);
            luaL_argerror(L, outer->argument, lua_pushfstring(L, "%s has no field '%s'", push_place(L, outer), key));
        }
        place.name = record->fields[i].name;
        read_item(L, scheduler, &record->fields[i], &value->list.items[i], &place);
    }
    if (last->is_rest) {
        if (numbers != (size_t)lua_rawlen(L, table)) {
            luaL_argerror(L, outer->argument,
                          lua_pushfstring(L, "%s has values in its list that are not from 1 on without gaps",
                                          push_place(L, outer)));
        }
        read_items(L, table, scheduler, last, &value->list.items[record->count - 1], outer);
    }
    for (int i = 0; i < record->count; i++) {
        if (value->list.items[i].kind == VALUE_NONE && !record->fields[i].optional) {
            place.name = record->fields[i].name;
            lua_pushnil(L);
            raise_type(L, -1, &record->fields[i], &place);
        }
    }
}

static void read_list(lua_State *L, int table, Scheduler *scheduler, const Parameter *parameter, Value *value,
                      const Place *outer) {
    read_items(L, table, scheduler, parameter, value, outer);
    if (count_keys(L, table) != value->list.count) {
        luaL_argerror(L, outer->argument,
                      lua_pushfstring(L, "%s must be a list, without other keys", push_place(L, outer)));
    }
}

static void read_map(lua_State *L, int table, Scheduler *scheduler, const Parameter *parameter, Value *value,
                     const Place *outer) {
    Place     place   = { outer, outer->argument, outer->depth + 1, {}, 0 };
    Parameter item    = parameter_item(parameter);
    value->list.count = 0;
    value->list.items = push_items(L, scheduler, count_keys(L, table) * 2);
    for (lua_pushnil(L); lua_next(L, table) != 0;) { // read_item takes the value away
        Value *entry = &value->list.items[value->list.count];
        if (lua_type(L, -2) != LUA_TSTRING) { // lua_tolstring would change a number, which confuses lua_next
            luaL_argerror(L, outer->argument, lua_pushfstring(L, "%s must have texts as keys", push_place(L, outer)));
        }
        *entry           = (Value){ .kind = VALUE_TEXT };
        entry->text.data = lua_tolstring(L, -2, &entry->text.length);
        place.name       = entry->text;
        read_item(L, scheduler, &item, &entry[1], &place);
        value->list.count += 2;
    }
}

// Without metamethods, and without new values in Lua: those could start finalizers of the script, which may close an
// object that was already read. Raises for what is wrong in the table
static bool read_table(lua_State *L, int index, Scheduler *scheduler, const Parameter *parameter, Value *value,
                       const Place *place) {
    constexpr int DEPTH_MAX = 32; // Tables can contain themselves
    int           table     = lua_absindex(L, index);
    if (lua_type(L, table) != LUA_TTABLE) {
        return false;
    }
    if (place->depth >= DEPTH_MAX) {
        luaL_argerror(L, place->argument, "too many tables in each other");
    }
    luaL_checkstack(L, 8, "too many tables in each other");
    if (parameter->kind == VALUE_RECORD) {
        read_record(L, table, scheduler, parameter->record, value, place);
    } else {
        (parameter->kind == VALUE_LIST ? read_list : read_map)(L, table, scheduler, parameter, value, place);
    }
    return true;
}

static const char CALLBACKS[] = "lunette.callbacks"; // Its address is the key of the table in the registry

// The table grows here, so the collector has to stand still until all arguments are read. The memory that is missing
// can make Lua collect, but then it runs no finalizers
static Callback keep_function(lua_State *L, int index, Scheduler *scheduler) {
    int function = lua_absindex(L, index);
    if (!scheduler->has_stopped_collector) {
        scheduler->has_stopped_collector = true;
        lua_gc(L, LUA_GCSTOP);
    }
    Callback callback = events_take(&scheduler->app->events);
    if (callback == 0) {
        luaL_error(L, "not enough memory for the arguments");
    }
    luaL_checkstack(L, 2, "too many tables in each other");
    lua_rawgetp(L, LUA_REGISTRYINDEX, CALLBACKS);
    lua_pushvalue(L, function);
    lua_rawseti(L, -2, callback);
    lua_pop(L, 1);
    return callback;
}

static void restart_collector(lua_State *L, Scheduler *scheduler) {
    if (scheduler->has_stopped_collector) {
        scheduler->has_stopped_collector = false;
        lua_gc(L, LUA_GCRESTART);
    }
}

// Strict: Lua itself would take "10" for a number and 10 for a text
static bool read_value(lua_State *L, int index, Scheduler *scheduler, const Parameter *parameter, const void *metatable,
                       Value *value, const Place *place) {
    int type = lua_type(L, index), ok = 0;
    if (type == LUA_TNIL || type == LUA_TNONE) {
        *value = (Value){}; // Then a callback that was left out is none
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
            if (type == LUA_TSTRING && parameter->takes_text) {
                value->kind      = VALUE_TEXT;
                value->text.data = lua_tolstring(L, index, &value->text.length);
                return true;
            }
            value->number = type == LUA_TNUMBER ? lua_tonumberx(L, index, &ok) : 0;
            break;
        case VALUE_TEXT:
            ok = type == LUA_TSTRING;
            if (ok) {
                value->text.data = lua_tolstring(L, index, &value->text.length);
            }
            break;
        case VALUE_OBJECT: {
            void *object = to_object(L, index, metatable);
            if (object != nullptr && parameter->type->destroy != nullptr) {
                object = handles_get(&scheduler->app->handles, *(const Handle *)object, parameter->type);
            }
            value->object = object;
            ok            = object != nullptr;
            break;
        }
        case VALUE_RECORD:
        case VALUE_LIST:
        case VALUE_MAP:
            return read_table(L, index, scheduler, parameter, value, place);
        case VALUE_FUNCTION:
            ok = type == LUA_TFUNCTION;
            if (ok && scheduler->keeps_functions) {
                value->callback = keep_function(L, index, scheduler);
            }
            break;
        case VALUE_ANY:
            ok = true;
            break;
        case VALUE_NONE:
        case VALUE_BLOCK:
            break;
    }
    return ok;
}

static int raise_argument(lua_State *L, int index, const Binding *binding, const Place *place) {
    const Parameter *parameter = &binding->signature.parameters[index - 1];
    if (parameter->kind == VALUE_OBJECT && to_object(L, index, binding->metatables[index - 1]) != nullptr) {
        return luaL_argerror(L, index, "it is closed");
    }
    return raise_type(L, index, parameter, place);
}

static void read_arguments(lua_State *L, const Binding *binding, Call *call) {
    const Signature *signature = &binding->signature;
    for (int i = 0; i < signature->count; i++) {
        const Parameter *parameter = &signature->parameters[i];
        Place            place     = { .argument = i + 1, .name = parameter->name };
        if (!read_value(L, i + 1, binding->scheduler, parameter, binding->metatables[i], &call->arguments[i], &place)) {
            raise_argument(L, i + 1, binding, &place);
        }
    }
}

static CallStatus run(lua_State *L, const Binding *binding, Call *call) {
    Scheduler *scheduler = binding->scheduler;
    events_drop(&scheduler->app->events); // Of a call that raised while it read its arguments
    read_arguments(L, binding, call);
    call->result.kind = VALUE_NONE;
    CallStatus status = binding->is_outside ? remote_call(call, binding->function) : binding->function->run(call);
    if (status == CALL_OK || status == CALL_WAITS) {
        events_keep(&scheduler->app->events);
    }
    restart_collector(L, scheduler);
    return status;
}

// Returns the number of results, or -1 with a message on top. Lua may raise here, so nothing of the module may be open
static int push_result(lua_State *L, const Binding *binding, const Call *call, CallStatus status) {
    const Signature *signature = &binding->signature;
    if (status == CALL_FAILED && signature->can_fail) {
        lua_pushnil(L);
        bind_push_error(L, &call->error);
        return 2;
    }
    if (status == CALL_FAILED || status == CALL_MISUSE) {
        lua_pushfstring(L, "%s: %s", binding->name, call->error.message);
        return -1;
    }
    if (status == CALL_OK && signature->result.kind == VALUE_NONE) {
        lua_pushboolean(L, 1);
        return signature->can_fail ? 1 : 0;
    }
    if (status == CALL_OK && matches(&signature->result, call->result.kind)) {
        push_value(L, &signature->result, &call->result);
        return 1;
    }
    lua_pushfstring(L, "%s returned something else than its description says", binding->name);
    return -1;
}

static int return_result(lua_State *L, int results) {
    if (results < 0) {
        luaL_where(L, 1);
        lua_insert(L, -2);
        lua_concat(L, 2);
        return lua_error(L);
    }
    return results;
}

// The operation has ended
static int finish(lua_State *L, int, lua_KContext wait) {
    const Binding *binding   = lua_touserdata(L, lua_upvalueindex(1));
    Scheduler     *scheduler = binding->scheduler;
    Operation     *operation = scheduler_ended(scheduler, wait);
    if (operation == nullptr) {
        return luaL_error(L, "%s was interrupted", binding->name);
    }
    Call call;
    call.app           = scheduler->app;
    call.operation     = operation;
    call.result.kind   = VALUE_NONE;
    Arena     *arena   = &scheduler->app->call;
    size_t     mark    = arena->used;
    CallStatus status  = operation->finish != nullptr ? operation->finish(operation, &call) : CALL_OK;
    int        results = push_result(L, binding, &call, status); // If this raises, the scheduler releases the operation
    arena_reset(arena, mark);
    scheduler_done(scheduler);
    return return_result(L, results);
}

static int dispatch(lua_State *L) {
    const Binding   *binding   = lua_touserdata(L, lua_upvalueindex(1));
    const Signature *signature = &binding->signature;
    if (!binding->allowed) {
        return luaL_error(L, "%s needs the capability '%s', which this app does not have", binding->name,
                          binding->function->capability);
    }
    if (lua_gettop(L) > signature->count && !signature->is_variadic) {
        int self = signature->is_method ? 1 : 0;
        return luaL_error(L, "%s takes at most %d arguments, got %d", binding->name, signature->count - self,
                          lua_gettop(L) - self);
    }
    if (signature->waits && !host_can_wait(L)) {
        return luaL_error(L, "%s waits, which works only in a task, and not in what Lua itself or `require` calls",
                          binding->name);
    }
    Call call;
    call.app                            = binding->scheduler->app;
    binding->scheduler->keeps_functions = binding->provided == nullptr;
    if (binding->provided != nullptr) {
        read_arguments(L, binding, &call);
        return binding->provided(L, binding->scheduler);
    }
    Arena     *arena  = &call.app->call;
    size_t     mark   = arena->used;
    CallStatus status = run(L, binding, &call);
    if (status == CALL_FAILED && strcmp(call.error.code, "no_memory") == 0) {
        // Lua does not see the memory of objects, so garbage may hold it. Finalizers can close the arguments, which is
        // why the second attempt reads them again
        arena_reset(arena, mark);
        lua_gc(L, LUA_GCCOLLECT);
        status = run(L, binding, &call);
    }
    if (status == CALL_WAITS && signature->waits) {
        arena_reset(arena, mark);
        return host_wait(L, scheduler_wait(binding->scheduler, call.operation), finish);
    }
    if (status == CALL_WAITS) {
        loop_release(call.app->loop, call.operation);
    }
    int results = push_result(L, binding, &call, status); // If this raises, bind_call or the scheduler resets the arena
    arena_reset(arena, mark);
    return return_result(L, results);
}

// ---- Setting up

// close and __close of every object. Upvalues: scheduler, type
static int close_object(lua_State *L) {
    Scheduler        *scheduler = lua_touserdata(L, lua_upvalueindex(1));
    const ObjectType *type      = lua_touserdata(L, lua_upvalueindex(2));
    void             *object    = to_object(L, 1, metatable_of(L, type));
    luaL_argexpected(L, object != nullptr, 1, type->name);
    if (type->destroy == nullptr) {
        return scheduler_close_task(L, scheduler, object);
    }
    handles_close(&scheduler->app->handles, *(const Handle *)object);
    return 0;
}

static int drop_object(lua_State *L) {
    Scheduler        *scheduler = lua_touserdata(L, lua_upvalueindex(1));
    const ObjectType *type      = lua_touserdata(L, lua_upvalueindex(2));
    const void       *object    = to_object(L, 1, metatable_of(L, type));
    if (object != nullptr) {
        handles_drop(&scheduler->app->handles, *(const Handle *)object);
    }
    return 0;
}

static int object_to_text(lua_State *L) {
    const Scheduler  *scheduler = lua_touserdata(L, lua_upvalueindex(1));
    const ObjectType *type      = lua_touserdata(L, lua_upvalueindex(2));
    const void       *object    = to_object(L, 1, metatable_of(L, type));
    luaL_argexpected(L, object != nullptr, 1, type->name);
    if (type->destroy == nullptr) {
        return scheduler_describe_task(L, object);
    }
    const Handle *handle  = object;
    bool          is_open = handles_get(&scheduler->app->handles, *handle, type) != nullptr;
    lua_pushfstring(L, is_open ? "%s %d" : "%s %d (closed)", type->name, (int)handle->index);
    return 1;
}
static void add_type_function(lua_State *L, Scheduler *scheduler, const ObjectType *type, const char *name,
                              lua_CFunction function) {
    lua_pushlightuserdata(L, scheduler);
    lua_pushlightuserdata(L, (void *)type);
    lua_pushcclosure(L, function, 2);
    lua_setfield(L, -2, name);
}

static void create_type(lua_State *L, Scheduler *scheduler, const ObjectType *type) {
    lua_newtable(L);
    lua_newtable(L); // Its methods
    add_type_function(L, scheduler, type, "close", close_object);
    lua_setfield(L, -2, "__index");
    add_type_function(L, scheduler, type, "__close", close_object);
    if (type->destroy != nullptr) {
        add_type_function(L, scheduler, type, "__gc", drop_object);
    }
    add_type_function(L, scheduler, type, "__tostring", object_to_text);
    lua_pushstring(L, type->name);
    lua_setfield(L, -2, "__name");
    lua_pushstring(L, type->name); // Instead of the metatable, which scripts must not change
    lua_setfield(L, -2, "__metatable");
    lua_rawsetp(L, LUA_REGISTRYINDEX, type);
}

typedef struct {
    Scheduler           *scheduler;
    const Module *const *modules;
    size_t               count;
    Records             *records;
    Error               *error;
    bool                 ok;
} Setup;

static Provided provided_function(const Function *function) {
    Provided provided = scheduler_function(function);
    return provided != nullptr ? provided : json_function(function);
}

// The table of the module is on top
static bool add_function(lua_State *L, const Setup *setup, const Module *module, const Function *function) {
    Binding *binding           = lua_newuserdatauv(L, sizeof(*binding), 0);
    *binding                   = (Binding){ .scheduler  = setup->scheduler,
                                            .function   = function,
                                            .provided   = provided_function(function),
                                            .allowed    = app_may(setup->scheduler->app, function->capability),
                                            .is_outside = remote_has(setup->scheduler->app->outside, function) };
    const Signature *signature = &binding->signature;
    if (!signature_parse(module, function, setup->records, &binding->signature, setup->error)) {
        return false;
    }
    if (function->run == nullptr && binding->provided == nullptr) {
        return error_set(setup->error, "invalid", "describe", "%s.%s does nothing", module->name, function->name);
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
    lua_newtable(L);
    lua_rawsetp(L, LUA_REGISTRYINDEX, CALLBACKS);
    for (size_t i = 0; i < setup->count; i++) { // All of them first: functions name types of later modules too
        for (const ObjectType *const *type = setup->modules[i]->types; type != nullptr && *type != nullptr; type++) {
            create_type(L, setup->scheduler, *type);
        }
    }
    for (size_t i = 0; i < setup->count; i++) {
        const Module *module = setup->modules[i];
        lua_newtable(L);
        for (size_t j = 0; j < module->function_count; j++) {
            if (!add_function(L, setup, module, &module->functions[j])) {
                return 0;
            }
        }
        lua_setglobal(L, module->name);
    }
    require_open(L, setup->scheduler->app);
    setup->ok = true;
    return 0;
}

bool bind_modules(Scheduler *scheduler, const Module *const *modules, size_t count, Error *error) {
    Records records = { .arena = &scheduler->app->kept };
    Setup   setup = { .scheduler = scheduler, .modules = modules, .count = count, .records = &records, .error = error };
    lua_State *L  = host_state(scheduler->host);
    lua_pushcfunction(L, set_up);
    lua_pushlightuserdata(L, &setup);
    if (host_call(L, "setting up modules", 1, 0) != HOST_OK) {
        return error_set(error, "failed", "set up", "%s", host_error(scheduler->host));
    }
    return setup.ok;
}

// ---- Events

// Leaves the function and its arguments on the stack, for scheduler_start
static int push_event(lua_State *L) {
    const EventCall *call = lua_touserdata(L, 1);
    lua_rawgetp(L, LUA_REGISTRYINDEX, CALLBACKS);
    lua_rawgeti(L, -1, call->callback);
    for (int i = 0; i < call->count; i++) {
        Parameter declared = { .kind = call->arguments[i].kind, .type = call->type };
        push_value(L, &declared, &call->arguments[i]);
    }
    return call->count + 1;
}

// The keys exist, so this needs no memory
static int forget_functions(lua_State *L) {
    Events *events = lua_touserdata(L, 1);
    lua_rawgetp(L, LUA_REGISTRYINDEX, CALLBACKS);
    for (Callback callback; (callback = events_forget(events)) != 0;) {
        lua_pushboolean(L, 0);
        lua_rawseti(L, -2, callback);
    }
    return 0;
}

void bind_start_events(Scheduler *scheduler) {
    lua_State *L                     = host_state(scheduler->host);
    Events    *events                = &scheduler->app->events;
    scheduler->has_stopped_collector = false; // The host has started it again if a call raised
    for (Event *event; (event = events_next(events)) != nullptr;) {
        EventCall *call = &event->call;
        lua_pushcfunction(L, push_event);
        lua_pushlightuserdata(L, call);
        Task *task = host_call(L, "handling an event", 1, call->count + 1) == HOST_OK
                         ? scheduler_start(scheduler, call->count)
                         : nullptr;
        if (task != nullptr) {
            scheduler_set_event(task, call);
        } else {
            scheduler_report(scheduler);
            if (call->ended != nullptr) {
                call->ended(call->user, false);
            }
        }
        free(event);
    }
    events_drop(events);
    if (events->released != 0) {
        lua_pushcfunction(L, forget_functions);
        lua_pushlightuserdata(L, events);
        if (host_call(L, "forgetting functions", 1, 0) != HOST_OK) {
            scheduler_report(scheduler);
        }
    }
}

HostStatus bind_call(lua_State *L, App *app, const char *what, int arguments, int results) {
    size_t     mark   = app->call.used;
    HostStatus status = host_call(L, what, arguments, results);
    arena_reset(&app->call, mark);
    return status;
}
