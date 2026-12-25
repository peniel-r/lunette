// Hostile scripts against the Lua host. Without arguments: all checks. With a name: one script that has to end the
// process, which the checks start as a process of its own.
#include "bind/host.h"

#include "test.h"

#include <lauxlib.h>
#include <stdlib.h>
#include <string.h>

constexpr uint32_t SOFT_MS = HAS_ASAN ? 400 : 100; // Everything is slower with it

static HostStatus run(Host *host, const char *code, int results) {
    lua_State *L      = host_state(host);
    HostStatus status = host_load(L, "@test.lua", code, strlen(code));
    return status == HOST_OK ? host_call(L, "main", 0, results) : status;
}

typedef struct {
    const char *name, *code;
    HostStatus  status;
    const char *message; // Part of the error
} Case;

static const Case CASES[] = {
    { "a normal script", "local t = {} for i = 1, 1000 do t[i] = i end assert(#t == 1000)", HOST_OK, "" },
    { "an error has a traceback", "local function f() error('oops') end f()", HOST_ERROR,
      "test.lua:1: oops\nstack tr" },
    { "an error that is a table", "error({})", HOST_ERROR, "table: " },
    { "a syntax error", "local = 1", HOST_ERROR, "test.lua:1:" },
    { "endless recursion", "load('local function f() local ' .. ('a,'):rep(180) .. 'b return 1 + f() end f()')()",
      HOST_ERROR, "stack overflow" },
    { "endless recursion through C", "local function f() return (('x'):gsub('x', f)) end f()", HOST_ERROR, "C stack" },
    { "nested coroutines without end", "local function f() return coroutine.wrap(f)() end f()", HOST_ERROR,
      "test.lua:1: test.lua:1: " },

    { "no files, no debug library", "assert(not (io or os or package or debug or require or dofile or loadfile))",
      HOST_OK, "" },
    { "bytecode is refused",
      "local f, why = load(string.dump(function() end), 'x', 'b') assert(not f and why:find('binary'), why)", HOST_OK,
      "" },
    { "load keeps its environment", "local e = {} load('x = 1', 'x', 't', e)() assert(e.x == 1 and x == nil)", HOST_OK,
      "" },

    { "resume and wrap work as usual",
      "local co = coroutine.create(function(a, b) local c = coroutine.yield(a + b) error('e' .. c, 0) end)\n"
      "local ok, sum = coroutine.resume(co, 1, 2) assert(ok and sum == 3)\n"
      "local ok, why = coroutine.resume(co, 'x') assert(not ok and why == 'ex')\n"
      "assert(not coroutine.resume(co) and coroutine.status(co) == 'dead')\n"
      "local n = 0 for a, b in coroutine.wrap(function() for i = 1, 3 do coroutine.yield(i, i) end end) do\n"
      "n = n + a + b end assert(n == 12)\n"
      "local ok, why = pcall(coroutine.wrap(function() error('w', 0) end)) assert(not ok and why:find('w$'))\n"
      "assert(not pcall(coroutine.resume, 1))",
      HOST_OK, "" },
    { "close runs the handlers of a coroutine",
      "local closed co = coroutine.create(function()\n"
      "local x <close> = setmetatable({}, { __close = function() closed = true end }) coroutine.yield() end)\n"
      "coroutine.resume(co) assert(coroutine.close(co) and closed)\n"
      "assert(not pcall(coroutine.close, 1))",
      HOST_OK, "" },

    { "memory: one huge string", "string.rep('x', 1 << 40)", HOST_MEMORY, "not enough memory" },
    { "memory: a table that grows", "local t = {} for i = 1, math.huge do t[i] = { i } end", HOST_MEMORY, "memory" },
    { "memory: growing in a coroutine", "coroutine.wrap(function() local s = 'x' while true do s = s .. s end end)()",
      HOST_MEMORY, "memory" },
    { "memory: caught without end", "while true do pcall(string.rep, 'x', 1 << 40) end", HOST_TIMEOUT, "main took" },
    { "memory: coroutines at the cap",
      "local keep = {} while true do pcall(function() while true do\n"
      "local co = coroutine.create(function() coroutine.yield() end) keep[#keep + 1] = co coroutine.resume(co)\n"
      "end end) keep = {} end",
      HOST_TIMEOUT, "main took" },

    { "time: endless loop", "local x = 0\nwhile true do x = x + 1 end", HOST_TIMEOUT, "test.lua:2: in" },
    { "time: empty loop", "while true do end", HOST_TIMEOUT, "main took longer than " },
    { "time: pcall in a loop", "while true do pcall(function() while true do end end) end", HOST_TIMEOUT, "main took" },
    { "time: pcall that returns after the error", "pcall(function() while true do end end)", HOST_TIMEOUT,
      "main took" },
    { "time: xpcall with a handler that loops",
      "local function loop() while true do end end while true do xpcall(loop, loop) end", HOST_TIMEOUT, "main took" },
    { "time: pcall in coroutines, four deep",
      "local function nest(n) while true do pcall(function()\n"
      "if n == 0 then while true do end end coroutine.wrap(nest)(n - 1) end) end end nest(4)",
      HOST_TIMEOUT, "main took" },
    { "time: coroutines created earlier",
      "local many = {} for i = 1, 1000 do many[i] = coroutine.create(function()\n"
      "while true do pcall(coroutine.yield) end end) end\n"
      "while true do for i = 1, #many do pcall(coroutine.resume, many[i]) end end",
      HOST_TIMEOUT, "main took" },
    { "time: close handler of a coroutine",
      "local co = coroutine.create(function() local x <close> = setmetatable({}, { __close = function()\n"
      "while true do pcall(function() while true do end end) end end }) coroutine.yield() end)\n"
      "coroutine.resume(co) coroutine.close(co)",
      HOST_TIMEOUT, "main took" },
    { "time: close handler after an error in wrap",
      "coroutine.wrap(function() local x <close> = setmetatable({}, { __close = function()\n"
      "while true do end end }) error('x') end)()",
      HOST_TIMEOUT, "main took" },
    { "time: comparing while sorting",
      "local t = {} for i = 1, 100 do t[i] = i end table.sort(t, function() while true do end end)", HOST_TIMEOUT,
      "main took" },
    { "time: replacing in a text", "(('x'):rep(1000)):gsub('x', function() while true do end end)", HOST_TIMEOUT,
      "main took" },
    { "time: the error's own text", "error(setmetatable({}, { __tostring = function() while true do end end }))",
      HOST_TIMEOUT, "main took" },
    { "time: a text method of strings that loops",
      "getmetatable('').__tostring = function() while true do end end while true do end", HOST_TIMEOUT, "main took" },
    { "that method is gone again", "getmetatable('').__tostring = nil", HOST_OK, "" },
    { "time: close handler of a coroutine that was stopped",
      "coroutine.wrap(function() local x <close> = setmetatable({}, { __close = function()\n"
      "while true do end end }) while true do end end)()",
      HOST_TIMEOUT, "main took" },
    { "xpcall works as usual",
      "local ok, why = xpcall(error, function(e) return e .. '!' end, 'x') assert(not ok and why == 'x!')\n"
      "assert(select('#', xpcall(function(...) return ... end, print, 1, nil, 3)) == 4)\n"
      "local co = coroutine.wrap(function() return xpcall(function() return coroutine.yield(1) end, print) end)\n"
      "assert(co() == 1) local ok, v = co(7) assert(ok and v == 7) assert(not pcall(xpcall, print))",
      HOST_OK, "" },
    { "time: metamethods",
      "local t = setmetatable({}, { __index = function(t, k) return t[k + 1] end })\n"
      "while true do pcall(function() return t[1] end) end",
      HOST_TIMEOUT, "main took" },
};

static const HostLimits LIMITS = { .memory_max = 16 << 20, .soft_ms = SOFT_MS, .hard_ms = 8000 };

static void check_scripts(void) {
    Host *strict = host_create(&LIMITS);
    // For the cases that have to reach the memory cap, however slow the computer is
    Host *patient = host_create(&(HostLimits){ .memory_max = LIMITS.memory_max, .soft_ms = 10'000, .hard_ms = 20'000 });
    check(strict != nullptr && patient != nullptr, "a host starts", "it does not");
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]) && strict != nullptr && patient != nullptr; i++) {
        const Case *c      = &CASES[i];
        Host       *host   = c->status == HOST_MEMORY ? patient : strict;
        ULONGLONG   start  = GetTickCount64();
        HostStatus  status = run(host, c->code, 0);
        ULONGLONG   took   = GetTickCount64() - start;
        const char *error  = status == HOST_OK ? "" : host_error(host);
        char        detail[2300];
        snprintf(detail, sizeof(detail), "status %d after %llu ms, %.300s", status, took, error);
        bool in_time = (took < SOFT_MS + 1500 || host == patient) &&
                       (status != HOST_TIMEOUT || took >= SOFT_MS - 20); // Steps of 16 ms
        check(status == c->status && strstr(error, c->message) != nullptr && in_time, c->name, detail);
        // The error of one script must not reach the next, and nothing may stay on the stack
        if (run(host, "return coroutine.wrap(function() local n = 0 for i = 1, 1e5 do n = n + 1 end return n end)()",
                1) != HOST_OK ||
            lua_tointeger(host_state(host), -1) != 100'000 || lua_gettop(host_state(host)) != 1) {
            check(false, "the host works afterwards", host_error(host));
        }
        lua_settop(host_state(host), 0);
    }
    host_destroy(strict);
    host_destroy(patient);
}

// A module that calls back into Lua while Lua calls it
static int call_back(lua_State *L) {
    lua_pushvalue(L, 1);
    lua_pushboolean(L, host_call(L, "handler", 0, 0) == HOST_OK);
    return 1;
}

static void check_nesting(void) {
    Host      *host = host_create(&LIMITS);
    lua_State *L    = host_state(host);
    lua_register(L, "call_back", call_back);
    check(run(host, "assert(not call_back(function() error('x') end)) assert(call_back(function() end))", 0) == HOST_OK,
          "an error in a nested call stays there", host_error(host));
    check(run(host, "while true do call_back(function() while true do end end) end", 0) == HOST_TIMEOUT,
          "a nested call does not extend the limit", host_error(host));
    check(run(host, "", 0) == HOST_OK, "the host works after a nested timeout", host_error(host));
    host_destroy(host);
}

static int wait_past_limit(lua_State *) {
    Sleep(SOFT_MS + 100);
    return 0;
}

static void check_recovery(void) {
    Host *host = host_create(&LIMITS);
    lua_register(host_state(host), "wait_past_limit", wait_past_limit);
    HostStatus first = run(host, "wait_past_limit()", 0);
    ULONGLONG  start = GetTickCount64();
    HostStatus next  = run(host, "while true do end", 0);
    ULONGLONG  took  = GetTickCount64() - start;
    char       detail[100];
    snprintf(detail, sizeof(detail), "status %d, then %d after %llu ms", first, next, took);
    check(next == HOST_TIMEOUT && took < SOFT_MS + 1500, "a call after one that ended late has its limit", detail);
    host_destroy(host);

    // Each failed string.rep leaves a buffer with a finalizer. Lua does not run those when memory is short
    host  = host_create(&(HostLimits){ .memory_max = 1 << 20, .soft_ms = 20'000, .hard_ms = 30'000 });
    first = run(host, "for i = 1, 20000 do pcall(string.rep, 'x', 1 << 40) end", 0);
    next  = run(host, "local t = {} for i = 1, 1000 do t[i] = { i } end", 0);
    snprintf(detail, sizeof(detail), "status %d, then %d, %zu KB in use", first, next, host_memory(host) / 1024);
    check(next == HOST_OK && host_memory(host) < 300 * 1024,
          "garbage with finalizers does not fill the memory for good", detail);
    host_destroy(host);
}

// Limits that strike at every possible moment, while coroutines come and go
static void check_races(void) {
    static const char CODE[]    = "local function churn(n) local co = coroutine.wrap(function(a) for i = 1, 5 do\n"
                                  "a = coroutine.yield({ a }) end end) for i = 1, 5 do co(i) end\n"
                                  "if n > 0 then coroutine.wrap(churn)(n - 1) end end\n"
                                  "for i = 1, 200 do pcall(churn, i % 8) end";
    Host             *host      = host_create(&(HostLimits){ .memory_max = 4 << 20, .soft_ms = 1, .hard_ms = 5000 });
    int               counts[4] = {};
    ULONGLONG         start     = GetTickCount64();
    while (GetTickCount64() - start < 3000) {
        counts[run(host, CODE, 0)]++;
        lua_settop(host_state(host), 0);
    }
    char text[100];
    snprintf(text, sizeof(text), "limits at random moments: %d finished, %d stopped", counts[HOST_OK],
             counts[HOST_TIMEOUT]);
    check(counts[HOST_TIMEOUT] > 100 && counts[HOST_ERROR] == 0 && counts[HOST_MEMORY] == 0, text, host_error(host));
    host_destroy(host);
}

static void check_leaks(void) {
    size_t before  = 0;
    DWORD  handles = 0, handles_after = 0;
    for (int i = 0; i < 1000; i++) {
        Host *host = host_create(&LIMITS);
        (void)run(host, "t = {} for i = 1, 100 do t[i] = coroutine.wrap(function() end) end", 0);
        host_destroy(host);
        if (i == 499) {
            GetProcessHandleCount(GetCurrentProcess(), &handles);
            before = private_bytes();
        }
    }
    GetProcessHandleCount(GetCurrentProcess(), &handles_after);
    long long growth = (long long)private_bytes() - (long long)before;
    char      detail[100];
    snprintf(detail, sizeof(detail), "%lld KB more after 500 hosts, handles %lu to %lu", growth / 1024, handles,
             handles_after);
    // ASan keeps freed memory on purpose
    check((growth < 512 * 1024 || HAS_ASAN) && handles_after <= handles, "1,000 hosts leave nothing behind", detail);
}

// Text that Lua takes over from C has to count, and to come back
static int give_block(lua_State *L) {
    size_t length = (size_t)luaL_checkinteger(L, 1);
    char  *block  = malloc(length + 1);
    if (block == nullptr) {
        return luaL_error(L, "no memory for the test");
    }
    memset(block, 'x', length);
    block[length] = 0;
    host_push_block(L, block, length);
    return 1;
}

static void check_blocks(void) {
    Host *host = host_create(&(HostLimits){ .memory_max = 16 << 20, .soft_ms = 10'000, .hard_ms = 20'000 });
    lua_register(host_state(host), "give_block", give_block);
    size_t before = host_memory(host);
    bool ok = run(host, "kept = give_block(5 << 20) assert(#kept == 5 << 20 and give_block(3) == 'xxx')", 0) == HOST_OK;
    check(ok && host_memory(host) >= before + (5 << 20), "text without a copy counts towards the cap",
          host_error(host));
    check(run(host, "local t = {} for i = 1, 5 do t[i] = give_block(5 << 20) end", 0) != HOST_OK,
          "too much of it is refused", "it is not");
    check(run(host, "for i = 1, 200 do local s = give_block(5 << 20) end", 0) == HOST_OK, "garbage of it is collected",
          host_error(host));
    ok = run(host, "kept = nil collectgarbage()", 0) == HOST_OK;
    check(ok && host_memory(host) < before + (1 << 20), "it stops to count when it is gone", host_error(host));
    host_destroy(host);
}
static const Case HANGS[] = {
    { "finalizer", "setmetatable({}, { __gc = function() while true do end end }) collectgarbage()", HOST_OK, "main" },
    { "pattern", "(('a'):rep(200000)):find(('a-'):rep(8) .. 'b')", HOST_OK, "main" },
    { "closing", "x = setmetatable({}, { __gc = function() while true do end end })", HOST_OK, "closing the app" },
};
constexpr size_t HANG_COUNT = sizeof(HANGS) / sizeof(HANGS[0]);

static int hang(const char *name) {
    for (size_t i = 0; i < HANG_COUNT; i++) {
        if (strcmp(HANGS[i].name, name) == 0) {
            Host *host = host_create(&(HostLimits){ .memory_max = 16 << 20, .soft_ms = 50, .hard_ms = 400 });
            (void)run(host, HANGS[i].code, 0);
            host_destroy(host);
        }
    }
    return 0; // The host should have ended the process before this
}

static void check_hangs(void) {
    PROCESS_INFORMATION processes[HANG_COUNT] = {};
    HANDLE              output[HANG_COUNT]    = {};
    wchar_t             path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    for (size_t i = 0; i < HANG_COUNT; i++) {
        HANDLE  writer;
        wchar_t command[MAX_PATH + 40];
        CreatePipe(&output[i], &writer, &(SECURITY_ATTRIBUTES){ sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE }, 0);
        SetHandleInformation(output[i], HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOW startup = { .cb = sizeof(startup), .dwFlags = STARTF_USESTDHANDLES, .hStdError = writer };
        _snwprintf(command, MAX_PATH + 40, L"\"%ls\" %hs", path, HANGS[i].name);
        CreateProcessW(path, command, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &processes[i]);
        CloseHandle(writer);
    }
    ULONGLONG start = GetTickCount64();
    for (size_t i = 0; i < HANG_COUNT; i++) {
        char  name[60], detail[400], text[200] = "";
        DWORD code = 0, length = 0;
        bool  ended = WaitForSingleObject(processes[i].hProcess, 10'000) == WAIT_OBJECT_0;
        if (!ended) {
            TerminateProcess(processes[i].hProcess, 1);
        }
        GetExitCodeProcess(processes[i].hProcess, &code);
        ReadFile(output[i], text, sizeof(text) - 1, &length, nullptr);
        for (DWORD more; ReadFile(output[i], text + length, sizeof(text) - 1 - length, &more, nullptr) && more > 0;) {
            length += more;
        }
        snprintf(name, sizeof(name), "a hanging %s ends the process", HANGS[i].name);
        snprintf(detail, sizeof(detail), "code %lu after %llu ms, %s", code, GetTickCount64() - start, text);
        check(ended && code == HOST_EXIT_HUNG && strstr(text, HANGS[i].message) != nullptr, name, detail);
        CloseHandle(output[i]);
        CloseHandle(processes[i].hThread);
        CloseHandle(processes[i].hProcess);
    }
}

int main(int argc, char **argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 1) {
        return hang(argv[1]);
    }
    check_scripts();
    check_nesting();
    check_recovery();
    check_races();
    check_blocks();
    check_leaks();
    check_hangs();
    return test_end();
}
