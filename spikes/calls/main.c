// Milestone 0: what does a call from Lua to C cost when a descriptor checks everything?
// Also: a call from C to Lua, a host, and long text with and without a copy.
#include "bind/host.h"

#include <lauxlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include <psapi.h> // Needs windows.h

constexpr int ROUNDS = 7, CALLS = 2'000'000, MAX_ARGUMENTS = 4;

typedef enum { TYPE_NONE, TYPE_INTEGER, TYPE_NUMBER, TYPE_TEXT, TYPE_SOUND } Type;

typedef struct {
    const char *data;
    size_t      length;
} Text;

typedef struct {
    union {
        lua_Integer integer;
        lua_Number  number;
        Text        text;
        void       *object;
    } arguments[MAX_ARGUMENTS], result;
    const char *error;
} Call;

typedef struct {
    const char *name;
    Type        arguments[MAX_ARGUMENTS], result;
    unsigned    capability;
    void (*run)(Call *call);
} Function;

typedef struct {
    uint32_t index, generation;
} Handle;

typedef struct {
    uint32_t generation;
    Type     type;
    void    *object;
} Slot;

static double      g_volume;
static Slot        g_slots[16]    = { [3] = { .generation = 7, .type = TYPE_SOUND, .object = &g_volume } };
static unsigned    g_capabilities = 0b101;
static size_t      g_arena_used; // Stands for the arena of the call
static const void *g_handle_type;

static void run_nothing(Call *) {}

static void run_add(Call *call) {
    call->result.integer = call->arguments[0].integer + call->arguments[1].integer;
}

static void run_length(Call *call) {
    call->result.integer = (lua_Integer)call->arguments[0].text.length;
}

static void run_set_volume(Call *call) {
    *(double *)call->arguments[0].object = call->arguments[1].number;
}

static const Function FUNCTIONS[] = {
    { "nothing", {}, TYPE_NONE, 0b1, run_nothing },
    { "add", { TYPE_INTEGER, TYPE_INTEGER }, TYPE_INTEGER, 0b1, run_add },
    { "length", { TYPE_TEXT }, TYPE_INTEGER, 0b1, run_length },
    { "set_volume", { TYPE_SOUND, TYPE_NUMBER }, TYPE_NONE, 0b100, run_set_volume },
};

static void *object_of(lua_State *L, int index, Type type) {
    const Handle *handle = lua_touserdata(L, index);
    if (handle == nullptr || !lua_getmetatable(L, index)) {
        return nullptr;
    }
    bool ours = lua_topointer(L, -1) == g_handle_type;
    lua_pop(L, 1);
    if (!ours || handle->index >= sizeof(g_slots) / sizeof(g_slots[0])) {
        return nullptr;
    }
    const Slot *slot = &g_slots[handle->index];
    return slot->generation == handle->generation && slot->type == type ? slot->object : nullptr;
}

static int dispatch(lua_State *L) {
    const Function *function = lua_touserdata(L, lua_upvalueindex(1));
    Call            call;
    int             i  = 0;
    int             ok = 1;
    call.error         = nullptr;
    if ((function->capability & ~g_capabilities) != 0) {
        return luaL_error(L, "%s needs a capability", function->name);
    }
    for (; i < MAX_ARGUMENTS && function->arguments[i] != TYPE_NONE; i++) {
        switch (function->arguments[i]) {
            case TYPE_INTEGER:
                call.arguments[i].integer = lua_tointegerx(L, i + 1, &ok);
                break;
            case TYPE_NUMBER:
                call.arguments[i].number = lua_tonumberx(L, i + 1, &ok);
                break;
            case TYPE_TEXT: // A number would be changed to text in place
                ok = lua_type(L, i + 1) == LUA_TSTRING;
                if (ok) {
                    call.arguments[i].text.data = lua_tolstring(L, i + 1, &call.arguments[i].text.length);
                }
                break;
            case TYPE_SOUND:
                call.arguments[i].object = object_of(L, i + 1, TYPE_SOUND);
                ok                       = call.arguments[i].object != nullptr;
                break;
            case TYPE_NONE:
                break;
        }
        if (!ok) {
            return luaL_argerror(L, i + 1, "wrong type, or closed");
        }
    }
    if (lua_gettop(L) > i) {
        return luaL_error(L, "%s takes %d arguments", function->name, i);
    }
    function->run(&call);
    g_arena_used = 0;
    if (call.error != nullptr) {
        lua_pushnil(L);
        lua_pushstring(L, call.error);
        return 2;
    }
    switch (function->result) {
        case TYPE_INTEGER:
            lua_pushinteger(L, call.result.integer);
            return 1;
        case TYPE_NUMBER:
            lua_pushnumber(L, call.result.number);
            return 1;
        default:
            return 0;
    }
}

static int raw_nothing(lua_State *) {
    return 0;
}

static int raw_add(lua_State *L) {
    lua_pushinteger(L, luaL_checkinteger(L, 1) + luaL_checkinteger(L, 2));
    return 1;
}

static double now_ms(void) {
    LARGE_INTEGER frequency, count;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&count);
    return (double)count.QuadPart * 1000 / (double)frequency.QuadPart;
}

static double private_kb(void) {
    PROCESS_MEMORY_COUNTERS_EX memory = { .cb = sizeof(memory) };
    GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&memory, sizeof(memory));
    return (double)memory.PrivateUsage / 1024;
}

static void must(HostStatus status, Host *host) {
    if (status != HOST_OK) {
        printf("FAIL  %s\n", host_error(host));
        exit(1);
    }
}

static double time_script(Host *host, const char *body) {
    char   code[300];
    double best = 1e9;
    snprintf(code, sizeof(code),
             "local nothing, add, length, set_volume, raw_nothing, raw_add, sound = ...\n"
             "for i = 1, %d do %s end",
             CALLS, body);
    lua_State *L = host_state(host);
    for (int round = 0; round < ROUNDS; round++) {
        must(host_load(L, "@bench", code, strlen(code)), host);
        for (size_t i = 0; i < sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]); i++) {
            lua_pushlightuserdata(L, (void *)&FUNCTIONS[i]);
            lua_pushcclosure(L, dispatch, 1);
        }
        lua_pushcfunction(L, raw_nothing);
        lua_pushcfunction(L, raw_add);
        Handle *handle = lua_newuserdatauv(L, sizeof(*handle), 0);
        *handle        = (Handle){ .index = 3, .generation = 7 };
        luaL_newmetatable(L, "Handle");
        g_handle_type = lua_topointer(L, -1);
        lua_setmetatable(L, -2);
        double start = now_ms();
        must(host_call(L, "bench", 7, 0), host);
        double took = now_ms() - start;
        best        = took < best ? took : best;
    }
    return best * 1e6 / CALLS; // ns
}

static void *release(void *, void *block, size_t, size_t) {
    free(block);
    return nullptr;
}

// A module has read a file into memory from malloc, and Lua gets the text
static double time_text(lua_State *L, size_t length, bool copy) {
    double best  = 1e9;
    int    count = length > 100'000 ? 200 : 5000;
    for (int round = 0; round < ROUNDS; round++) {
        double total = 0;
        for (int i = 0; i < count; i++) {
            char *text = malloc(length + 1);
            if (text == nullptr) {
                exit(1);
            }
            memset(text, 'x', length);
            text[length] = 0;
            double start = now_ms();
            if (copy) {
                lua_pushlstring(L, text, length);
                free(text);
            } else {
                lua_pushexternalstring(L, text, length, release, nullptr);
            }
            total += now_ms() - start;
            lua_pop(L, 1);
        }
        lua_gc(L, LUA_GCCOLLECT);
        best = total / count < best ? total / count : best;
    }
    return best * 1000; // µs
}

int main(void) {
    static const HostLimits LIMITS = { .memory_max = 64 << 20, .soft_ms = 10'000, .hard_ms = 20'000 };
    static const struct {
        const char *name, *body;
    } SCRIPTS[] = {
        { "nothing, bare C function", "raw_nothing()" },
        { "nothing, with a descriptor", "nothing()" },
        { "add(1, 2), bare C function", "raw_add(i, 2)" },
        { "add(1, 2), with a descriptor", "add(i, 2)" },
        { "length(text), with a descriptor", "length('some text')" },
        { "set_volume(sound, 0.5), with a descriptor and a handle", "set_volume(sound, 0.5)" },
    };
    setvbuf(stdout, nullptr, _IONBF, 0);

    Host  *hosts[50];
    double memory = private_kb(), start = now_ms();
    for (int i = 0; i < 50; i++) {
        hosts[i] = host_create(&LIMITS);
        if (hosts[i] == nullptr) {
            return 1;
        }
    }
    printf("%7.0f KB private memory per host, %zu KB of it in Lua, %.2f ms to create\n", (private_kb() - memory) / 50,
           host_memory(hosts[0]) / 1024, (now_ms() - start) / 50);
    for (int i = 1; i < 50; i++) {
        host_destroy(hosts[i]);
    }

    Host      *host = hosts[0];
    lua_State *L    = host_state(host);
    double     loop = time_script(host, "");
    for (size_t i = 0; i < sizeof(SCRIPTS) / sizeof(SCRIPTS[0]); i++) {
        printf("%7.1f ns  %s\n", time_script(host, SCRIPTS[i].body) - loop, SCRIPTS[i].name);
    }

    must(host_load(L, "@handler", "return function(x) return x end", 31), host);
    must(host_call(L, "handler", 0, 1), host);
    double best = 1e9;
    for (int round = 0; round < ROUNDS; round++) {
        start = now_ms();
        for (int i = 0; i < 500'000; i++) {
            lua_pushvalue(L, -1);
            lua_pushinteger(L, i);
            must(host_call(L, "handler", 1, 0), host);
        }
        double took = (now_ms() - start) * 1e6 / 500'000;
        best        = took < best ? took : best;
    }
    printf("%7.1f ns  from C to a Lua function and back, with new limits\n", best);
    lua_pop(L, 1);

    for (size_t length = 1024; length <= 4 << 20; length *= 64) {
        printf("%7zu KB of text to Lua: %.2f us copied, %.2f us without a copy\n", length / 1024,
               time_text(L, length, true), time_text(L, length, false));
    }
    host_destroy(host);
    return 0;
}
