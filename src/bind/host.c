#include "bind/host.h"

#include <lauxlib.h>
#include <lualib.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

constexpr uint64_t TICKS_PER_MS = 10'000; // Of QueryUnbiasedInterruptTime, which stands still while the PC sleeps

struct Host {
    lua_State *main;
    size_t     memory, memory_max;
    uint64_t   soft, hard;
    int        depth;   // Of host_call within host_call
    bool       stopped; // The hook raised its error in this call
    bool       refused; // The cap refused memory in this call
    char       error[2048];

    // Shared with the watchdog
    HANDLE               thread, watchdog, wake;
    const char          *what;
    _Atomic(lua_State *) running;   // The coroutine that runs now. nullptr: unknown
    atomic_uint_fast64_t started;   // 0: nothing runs
    atomic_bool          timed_out; // Past the soft limit. Every coroutine that goes on gets the hook
    atomic_bool          resting;   // The watchdog waits without a timeout
    atomic_bool          closing;
};

static uint64_t now(void) {
    ULONGLONG ticks;
    QueryUnbiasedInterruptTime(&ticks);
    return ticks;
}

// ---- Memory

static void *reallocate(void *user, void *block, size_t old_size, size_t size) {
    Host *host = user;
    old_size   = block != nullptr ? old_size : 0; // Without a block it is the type of the object
    if (size == 0) {
        // Running out of memory inside of lua_resume can leave a dead coroutine here
        uintptr_t running = (uintptr_t)atomic_load_explicit(&host->running, memory_order_relaxed);
        if (running - (uintptr_t)block < old_size) {
            atomic_store(&host->running, nullptr);
        }
        free(block);
        host->memory -= old_size;
        return nullptr;
    }
    if (size > old_size && size - old_size > host->memory_max - host->memory) {
        host->refused = true;
        return nullptr; // Lua collects garbage and tries once more
    }
    void *moved = realloc(block, size);
    if (moved != nullptr) {
        host->memory += size - old_size;
    }
    return moved;
}

// ---- Time

static void on_count(lua_State *L, lua_Debug *info);

// Takes effect at the next instruction
static void arm(lua_State *L) {
    lua_sethook(L, on_count, LUA_MASKCOUNT, 1);
}

static void on_count(lua_State *L, lua_Debug *) {
    Host *host = host_of(L);
    if (!atomic_load(&host->timed_out)) { // Left over from an earlier call
        lua_sethook(L, nullptr, 0, 0);
        if (!atomic_load(&host->timed_out)) {
            return;
        }
        arm(L); // The watchdog came in between
    }
    // The hook stays, so a pcall that catches the error gets the next one at once
    if (!host->stopped) {
        host->stopped = true;
        snprintf(host->error, sizeof(host->error), "%s took longer than %llu ms", host->what,
                 (unsigned long long)(host->soft / TICKS_PER_MS));
        luaL_traceback(L, L, host->error, 0);
        snprintf(host->error, sizeof(host->error), "%s", lua_tostring(L, -1));
        lua_pop(L, 1);
    }
    luaL_error(L, "%s took too long", host->what);
}

// The hook belongs to one coroutine, so it has to follow when another one runs. `running` changes first: from then on
// the watchdog arms the right one, and before that `timed_out` is already set.
static void enter(Host *host, lua_State *L) {
    atomic_store(&host->running, L);
    if (atomic_load(&host->timed_out)) {
        arm(L);
    }
}

static bool is_past(const Host *host, uint64_t limit) {
    uint64_t started = atomic_load(&host->started);
    return started != 0 && now() - started >= limit;
}

// Lua allows lua_sethook during an interrupt, which is what a suspended thread amounts to. Until the thread goes on,
// nothing here may allocate or take a lock, because the thread may hold it.
static void interrupt(Host *host) {
    CONTEXT context = { .ContextFlags = CONTEXT_CONTROL };
    if (SuspendThread(host->thread) == (DWORD)-1) {
        return;
    }
    if (GetThreadContext(host->thread, &context)) { // SuspendThread does not wait until the thread stands still
        if (is_past(host, host->hard) && !IsDebuggerPresent()) {
            HANDLE      output = GetStdHandle(STD_ERROR_HANDLE);
            const char *text[] = { "lunette: ", host->what, " hangs, ending the app\n" };
            for (size_t i = 0; i < 3; i++) {
                DWORD written;
                WriteFile(output, text[i], (DWORD)strlen(text[i]), &written, nullptr);
            }
            TerminateProcess(GetCurrentProcess(), HOST_EXIT_HUNG); // ExitProcess would wait for locks
        }
        lua_State *running = atomic_load(&host->running);
        if (is_past(host, host->soft) && !atomic_load(&host->timed_out)) {
            atomic_store(&host->timed_out, true);
            if (running != nullptr) {
                arm(running);
            }
        }
    }
    ResumeThread(host->thread);
}

static DWORD WINAPI watch(void *user) {
    Host *host = user;
    while (!atomic_load(&host->closing)) {
        uint64_t started = atomic_load(&host->started);
        if (started == 0) {
            atomic_store(&host->resting, true);
            if (atomic_load(&host->started) == 0 && !atomic_load(&host->closing)) {
                WaitForSingleObject(host->wake, INFINITE);
            }
            atomic_store(&host->resting, false);
            continue;
        }
        uint64_t limit   = atomic_load(&host->timed_out) ? host->hard : host->soft;
        uint64_t elapsed = now() - started;
        if (elapsed >= limit) {
            interrupt(host);
            WaitForSingleObject(host->wake, 1);
        } else {
            WaitForSingleObject(host->wake, (DWORD)((limit - elapsed) / TICKS_PER_MS + 1));
        }
    }
    return 0;
}

static void begin(Host *host, lua_State *L, const char *what) {
    if (host->depth++ > 0) {
        return;
    }
    host->what = what;
    atomic_store(&host->running, L);
    atomic_store(&host->started, now());
    if (atomic_load(&host->resting) && atomic_exchange(&host->resting, false)) {
        SetEvent(host->wake);
    }
}

static HostStatus end(Host *host, lua_State *L, int status, int base) {
    bool stopped = host->stopped;
    if (!stopped && status != LUA_OK) {
        const char *message = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "unknown error";
        snprintf(host->error, sizeof(host->error), "%s", message);
    }
    if (stopped || status != LUA_OK) { // `stopped` also when the script caught the error with its last instruction
        lua_settop(L, base);
    }
    if (--host->depth == 0) {
        if (host->refused) {
            // Short of memory, Lua collects without running finalizers, and its next normal collection can lie beyond
            // the cap. The first collection runs them, the second frees their objects. Still under the hard limit
            lua_gc(L, LUA_GCCOLLECT);
            lua_gc(L, LUA_GCCOLLECT);
            host->refused = false;
        }
        atomic_store(&host->started, 0); // Before the rest: from here on the watchdog changes nothing
        host->stopped = false;
        if (atomic_exchange(&host->timed_out, false)) {
            SetEvent(host->wake); // It waits for the hard limit of this call and would miss the next one
        }
    }
    return stopped ? HOST_TIMEOUT : status == LUA_OK ? HOST_OK : status == LUA_ERRMEM ? HOST_MEMORY : HOST_ERROR;
}

// ---- What scripts see

// As auxresume in lcorolib.c. Returns the number of results, or -1 and pushes the error
static int resume(lua_State *L, lua_State *coroutine, int arguments) {
    if (!lua_checkstack(coroutine, arguments)) {
        lua_pushliteral(L, "too many arguments to resume");
        return -1;
    }
    Host *host = host_of(L);
    int   results;
    lua_xmove(L, coroutine, arguments);
    enter(host, coroutine);
    int status = lua_resume(coroutine, L, arguments, &results);
    enter(host, L);
    if (status != LUA_OK && status != LUA_YIELD) {
        lua_xmove(coroutine, L, 1);
        return -1;
    }
    if (!lua_checkstack(L, results + 1)) {
        lua_pop(coroutine, results);
        lua_pushliteral(L, "too many results to resume");
        return -1;
    }
    lua_xmove(coroutine, L, results);
    return results;
}

static int l_resume(lua_State *L) {
    lua_State *coroutine = lua_tothread(L, 1);
    luaL_argexpected(L, coroutine != nullptr, 1, "thread");
    int results = resume(L, coroutine, lua_gettop(L) - 1);
    lua_pushboolean(L, results >= 0);
    lua_insert(L, results >= 0 ? -(results + 1) : -2);
    return results >= 0 ? results + 1 : 2;
}

// As luaB_auxwrap in lcorolib.c
static int call_wrapped(lua_State *L) {
    lua_State *coroutine = lua_tothread(L, lua_upvalueindex(1));
    int        results   = resume(L, coroutine, lua_gettop(L));
    if (results >= 0) {
        return results;
    }
    // Lua leaves hooks off in a coroutine that one has stopped, so its __close handlers could run without end
    int status = lua_status(coroutine);
    if (status != LUA_OK && status != LUA_YIELD && !atomic_load(&host_of(L)->timed_out)) {
        enter(host_of(L), coroutine); // Runs its __close handlers
        status = lua_closethread(coroutine, L);
        enter(host_of(L), L);
        lua_xmove(coroutine, L, 1);
    }
    if (status != LUA_ERRMEM && lua_type(L, -1) == LUA_TSTRING) {
        luaL_where(L, 1);
        lua_insert(L, -2);
        lua_concat(L, 2);
    }
    return lua_error(L);
}

static int l_wrap(lua_State *L) {
    luaL_checktype(L, 1, LUA_TFUNCTION);
    lua_State *coroutine = lua_newthread(L);
    lua_pushvalue(L, 1);
    lua_xmove(L, coroutine, 1);
    lua_pushcclosure(L, call_wrapped, 1);
    return 1;
}

// Upvalue: the original
static int l_close(lua_State *L) {
    lua_CFunction original  = lua_tocfunction(L, lua_upvalueindex(1));
    lua_State    *coroutine = lua_tothread(L, 1);
    if (coroutine == nullptr || coroutine == L || lua_status(coroutine) == LUA_OK) {
        return original(L); // Raises, closes itself, or has no handlers to run
    }
    enter(host_of(L), coroutine);
    int results = original(L);
    enter(host_of(L), L);
    return results;
}

// Message handler, called before the error leaves the hook, where Lua has turned hooks off: a handler written in Lua
// could run without end. Upvalue: the handler of the script
static int handle_message(lua_State *L) {
    if (!atomic_load(&host_of(L)->timed_out)) {
        lua_pushvalue(L, lua_upvalueindex(1));
        lua_insert(L, 1);
        lua_call(L, lua_gettop(L) - 1, 1);
    }
    return 1;
}

// Upvalue: the original
static int l_xpcall(lua_State *L) {
    luaL_checktype(L, 2, LUA_TFUNCTION);
    lua_pushvalue(L, 2);
    lua_pushcclosure(L, handle_message, 1);
    lua_replace(L, 2);
    return lua_tocfunction(L, lua_upvalueindex(1))(L);
}

// Upvalue: the original. Damaged bytecode can crash Lua, so only text is allowed
static int l_load(lua_State *L) {
    if (lua_gettop(L) < 3) {
        lua_settop(L, 3);
    }
    lua_pushliteral(L, "t");
    lua_replace(L, 3);
    return lua_tocfunction(L, lua_upvalueindex(1))(L);
}

static void wrap_original(lua_State *L, const char *name, lua_CFunction function) {
    lua_getfield(L, -1, name);
    lua_pushcclosure(L, function, 1);
    lua_setfield(L, -2, name);
}

// Not here: io, os, package and debug
static int open_libraries(lua_State *L) {
    // With its usual settings Lua falls behind when garbage has finalizers, as all objects of Lunette do: memory grew
    // without end in a loop that created and dropped them
    lua_gc(L, LUA_GCGEN);
    static const luaL_Reg LIBRARIES[] = {
        { LUA_GNAME, luaopen_base },        { LUA_COLIBNAME, luaopen_coroutine }, { LUA_MATHLIBNAME, luaopen_math },
        { LUA_STRLIBNAME, luaopen_string }, { LUA_TABLIBNAME, luaopen_table },    { LUA_UTF8LIBNAME, luaopen_utf8 },
    };
    for (size_t i = 0; i < sizeof(LIBRARIES) / sizeof(LIBRARIES[0]); i++) {
        luaL_requiref(L, LIBRARIES[i].name, LIBRARIES[i].func, 1);
        lua_pop(L, 1);
    }
    lua_pushglobaltable(L);
    lua_pushnil(L);
    lua_setfield(L, -2, "dofile");
    lua_pushnil(L);
    lua_setfield(L, -2, "loadfile");
    wrap_original(L, "load", l_load);
    wrap_original(L, "xpcall", l_xpcall);

    lua_getfield(L, -1, LUA_COLIBNAME);
    lua_pushcfunction(L, l_resume);
    lua_setfield(L, -2, "resume");
    lua_pushcfunction(L, l_wrap);
    lua_setfield(L, -2, "wrap");
    wrap_original(L, "close", l_close);
    return 0;
}

static int add_traceback(lua_State *L) {
    // Texts, such as the error of the hook, must not reach a __tostring of the script. See handle_message
    const char *message = lua_type(L, 1) == LUA_TSTRING ? lua_tostring(L, 1) : luaL_tolstring(L, 1, nullptr);
    luaL_traceback(L, L, message, 1);
    return 1;
}

// ---- Interface

Host *host_create(const HostLimits *limits) {
    Host *host = calloc(1, sizeof(*host));
    if (host == nullptr) {
        return nullptr;
    }
    host->memory_max = limits->memory_max;
    host->soft       = limits->soft_ms * TICKS_PER_MS;
    host->hard       = limits->hard_ms * TICKS_PER_MS;
    host->main       = lua_newstate(reallocate, host, luaL_makeseed(nullptr));
    if (host->main != nullptr) {
        *(Host **)lua_getextraspace(host->main) = host; // Copied to every coroutine
        lua_pushcfunction(host->main, open_libraries);
        host->wake   = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        host->thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, GetCurrentThreadId());
        if (host->wake != nullptr && host->thread != nullptr && lua_pcall(host->main, 0, 0, 0) == LUA_OK) {
            host->watchdog = CreateThread(nullptr, 64 * 1024, watch, host, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
        }
    }
    if (host->watchdog == nullptr) {
        host_destroy(host);
        return nullptr;
    }
    return host;
}

void host_destroy(Host *host) {
    if (host == nullptr) {
        return;
    }
    if (host->main != nullptr) {
        begin(host, host->main, "closing the app");
        lua_close(host->main);
        atomic_store(&host->started, 0);
    }
    if (host->watchdog != nullptr) {
        atomic_store(&host->closing, true);
        SetEvent(host->wake);
        WaitForSingleObject(host->watchdog, INFINITE);
        CloseHandle(host->watchdog);
    }
    if (host->wake != nullptr) {
        CloseHandle(host->wake);
    }
    if (host->thread != nullptr) {
        CloseHandle(host->thread);
    }
    free(host);
}

lua_State *host_state(Host *host) {
    return host->main;
}

Host *host_of(lua_State *L) {
    return *(Host **)lua_getextraspace(L);
}

size_t host_memory(const Host *host) {
    return host->memory;
}

const char *host_error(const Host *host) {
    return host->error;
}

void host_push_block(lua_State *L, char *block, size_t length) {
    Host *host = host_of(L);
    if (length + 1 > host->memory_max - host->memory) {
        lua_gc(L, LUA_GCCOLLECT); // Lua does not know this memory, so it did not collect in time
    }
    if (length + 1 > host->memory_max - host->memory) {
        host->refused = true;
        free(block);
        luaL_error(L, "not enough memory");
    }
    host->memory += length + 1;
    lua_pushexternalstring(L, block, length, reallocate, host); // Which also frees it if this raises
}

HostStatus host_load(lua_State *L, const char *name, const char *text, size_t length) {
    Host *host = host_of(L);
    int   base = lua_gettop(L);
    begin(host, L, name + (*name == '@'));
    return end(host, L, luaL_loadbufferx(L, text, length, name, "t"), base);
}

HostStatus host_call(lua_State *L, const char *what, int arguments, int results) {
    Host *host = host_of(L);
    int   base = lua_gettop(L) - arguments - 1;
    begin(host, L, what);
    lua_pushcfunction(L, add_traceback);
    lua_insert(L, base + 1);
    int status = lua_pcall(L, arguments, results, base + 1);
    lua_remove(L, base + 1);
    return end(host, L, status, base);
}
