// Timers, work on other threads, tasks, and what scripts can do to them
#include "bind/bind.h"
#include "modules/modules.h"
#include "test.h"

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

// ---- Loop

static uint32_t g_random = 12345;

static uint32_t next_random(uint32_t below) {
    g_random = g_random * 1664525 + 1013904223;
    return (g_random >> 8) % below;
}

static void check_timers(void) {
    constexpr int     COUNT = 2'000;
    static Operation *timers[COUNT];
    Loop             *loop = loop_create();
    bool              ok   = loop != nullptr && loop_next(loop, true) == nullptr;
    for (int i = 0; i < COUNT; i++) {
        timers[i]         = loop_sleep(loop, next_random(100) / 1000.0);
        ok                = ok && timers[i] != nullptr;
        timers[i]->waiter = &timers[i];
    }
    int left = COUNT;
    for (int i = 0; i < COUNT; i += 3) {
        loop_release(loop, timers[i]);
        timers[i] = nullptr;
        left--;
    }
    uint64_t due = 0;
    for (Operation *timer; (timer = loop_next(loop, true)) != nullptr; left--) {
        ok  = ok && timer->due >= due && *(Operation **)timer->waiter == timer;
        due = timer->due;
        loop_release(loop, timer);
    }
    check(ok && left == 0, "2,000 timers end in order, except those that were released", "they do not");

    Operation *a = loop_sleep(loop, 0.01), *b = loop_sleep(loop, 0.01), *c = loop_sleep(loop, 0);
    b->due = a->due;
    ok     = loop_next(loop, true) == c && loop_next(loop, true) == a && loop_next(loop, true) == b;
    check(ok, "timers for the same time end in the order they began", "they do not");
    loop_release(loop, a);
    loop_release(loop, b);
    loop_release(loop, c);
    ok = loop_sleep(loop, 1e9) != nullptr && loop_next(loop, false) == nullptr;
    check(ok && !loop_is_duration(-0.001) && !loop_is_duration(1e10) && !loop_is_duration((double)NAN) &&
              loop_is_duration(0),
          "a long timer does not end at once, and absurd ones are refused", "wrong");
    loop_destroy(loop);
}

// ---- A module that works on other threads

static atomic_int g_working, g_finished, g_existing;

typedef struct {
    Operation operation;
    HANDLE    cancelled;
    DWORD     ms;
    size_t    length;
    char      text[];
} Work;

static void work_run(Operation *operation) {
    Work *work = (Work *)operation;
    g_working++;
    WaitForSingleObject(work->cancelled, work->ms);
    for (size_t i = 0; i < work->length; i++) {
        work->text[i] = (char)(work->text[i] >= 'a' && work->text[i] <= 'z' ? work->text[i] - 32 : work->text[i]);
    }
    g_working--;
    g_finished++;
}

static CallStatus work_finish(Operation *operation, Call *call) {
    Work *work = (Work *)operation;
    if (work->length == 0) {
        return call_fail(call, "invalid", "work", "there is no text");
    }
    call->result = (Value){ .kind = VALUE_TEXT, .text = { work->text, work->length } }; // Copied before it is destroyed
    return CALL_OK;
}

static void work_cancel(Operation *operation) {
    SetEvent(((Work *)operation)->cancelled);
}

static void work_destroy(Operation *operation) {
    CloseHandle(((Work *)operation)->cancelled);
    free(operation);
    g_existing--;
}

static CallStatus test_work(Call *call) {
    Text  text = call->arguments[1].text;
    Work *work = calloc(1, sizeof(*work) + text.length + 1);
    if (work == nullptr) {
        return call_work(call, nullptr);
    }
    g_existing++;
    work->operation =
        (Operation){ .work = work_run, .finish = work_finish, .cancel = work_cancel, .destroy = work_destroy };
    work->cancelled = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    work->ms        = (DWORD)call->arguments[0].integer;
    work->length    = text.length;
    memcpy(work->text, text.data, text.length);
    return call_work(call, &work->operation);
}

static CallStatus test_wrongly_pending(Call *call) {
    return call_wait(call, loop_sleep(call->app->loop, 0));
}

static CallStatus test_no_memory(Call *call) {
    return call_wait(call, nullptr);
}

static CallStatus test_not_pending(Call *call) {
    call->result = (Value){ .kind = VALUE_INTEGER, .integer = 5 };
    return CALL_OK;
}

static const Function FUNCTIONS[] = {
    { "work", test_work, "ms: integer, text: string", "later string | error", nullptr, "." },
    { "wrongly_pending", test_wrongly_pending, "", "", nullptr, "." },
    { "no_memory", test_no_memory, "", "later error", nullptr, "." },
    { "not_pending", test_not_pending, "", "later integer", nullptr, "." },
};
static const Module TEST_MODULE = {
    .name           = "test",
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};

// ---- An app

static const HostLimits    LIMITS  = { .memory_max = 32 << 20, .soft_ms = 10'000, .hard_ms = 20'000 };
static const Package       PACKAGE = { .name = "test" };
static const Module *const ALL[]   = { &TEST_MODULE, &ASYNC_MODULE, &BUFFER_MODULE, &LOG_MODULE, &TIME_MODULE };

typedef struct {
    App       app;
    Host     *host;
    Scheduler scheduler;
} Running;

static bool start(Running *running, const HostLimits *limits) {
    Error error   = {};
    bool  ok      = app_open(&running->app, &PACKAGE);
    running->host = host_create(limits);
    scheduler_open(&running->scheduler, running->host, &running->app);
    return running->host != nullptr && bind_modules(&running->scheduler, ALL, 5, &error) && ok;
}

static void stop(Running *running) {
    if (running->host != nullptr) {
        scheduler_close(&running->scheduler);
    }
    host_destroy(running->host);
    app_close(&running->app);
}

static bool begin(Running *running, const char *code) {
    return host_load(host_state(running->host), "@test.lua", code, strlen(code)) == HOST_OK &&
           scheduler_start(&running->scheduler, 0);
}

// Until all tasks have ended. Returns how many failed
static int run(Running *running, const char *code) {
    running->scheduler.failures = 0;
    if (!begin(running, code)) {
        return -1;
    }
    while (scheduler_turn(&running->scheduler, true)) {}
    return running->scheduler.failures;
}

static const struct {
    const char *name, *code, *error; // nullptr: it must work
} SCRIPTS[] = {
    { "tasks take turns while others sleep",
      "local order = {}\n"
      "local function f(name, s) time.sleep(s) order[#order + 1] = name end\n"
      "local a, b, c = async.start(f, 'a', 0.09), async.start(f, 'b', 0.01), async.start(f, 'c', 0.05)\n"
      "a:wait() b:wait() c:wait() assert(table.concat(order) == 'bca', table.concat(order))",
      nullptr },
    { "arguments and results, also nil",
      "local t = async.start(function(...) time.sleep(0) return select('#', ...), ... end, nil, 'x', nil)\n"
      "for i = 1, 2 do local r = table.pack(t:wait()) assert(r.n == 4 and r[1] == 3 and r[3] == 'x') end",
      nullptr },
    { "a function of C as a task", "assert(async.start(math.max, 3, 7):wait() == 7)", nullptr },
    { "a task starts later, in order",
      "local s = '' local t = async.start(function() s = s .. 'a' end) async.start(function() s = s .. 'b' end)\n"
      "assert(s == '') t:wait() time.sleep(0) assert(s == 'ab')",
      nullptr },
    { "sleeping takes the time it should",
      "local t = time.now() time.sleep(0.05) t = time.now() - t assert(t >= 0.049 and t < 1, t)", nullptr },
    { "the clock of the PC", "local t = time.unix() assert(t > 1.7e9 and t < 1e10)", nullptr },
    { "the date", // Of a Friday. At noon in London no place on earth has another day, except for a few islands
      "local d = time.date(1735041600 + 3 * 86400) assert(d.year == 2024 and d.month == 12 and d.day == 27, d.day)\n"
      "assert(d.weekday == 5 and d.minute < 60 and d.second == 0 and d.hour < 24)\n"
      "assert(d.month_name ~= '' and d.weekday_name ~= '' and d.short_time ~= '' and #d.long_date > 6)",
      nullptr },
    { "the date is now if nothing else is said",
      "local a, d, b = time.date(time.unix() - 1), time.date(), time.date(time.unix() + 1)\n"
      "local function n(t) return ((t.day * 24 + t.hour) * 60 + t.minute) * 60 + t.second end\n"
      "assert(d.day == 1 or (n(a) <= n(d) and n(d) <= n(b)))",
      nullptr },
    { "each weekday has its number and its name",
      "local names = {} for i = 1, 7 do local d = time.date(1735041600 + (i + 5) * 86400) assert(d.weekday == i, "
      "d.weekday) names[d.weekday_name] = true end local n = 0 for _ in pairs(names) do n = n + 1 end assert(n == 7)",
      nullptr },
    { "a time that is no date", "time.date(1e300)", "is no time from 1970 to 9999" },
    { "nor before 1970", "time.date(-1)", "is no time from 1970 to 9999" },
    { "nor a number that is none", "time.date(0 / 0)", "is no time from 1970 to 9999" },
    { "wait raises the error itself",
      "local e = {} local ok, got = pcall(async.start(function() time.sleep(0) error(e) end).wait) assert(not ok)\n"
      "local t = async.start(function() time.sleep(0) error(e) end) ok, got = pcall(t.wait, t)\n"
      "assert(not ok and got == e) ok, got = pcall(t.wait, t) assert(not ok and got == e)",
      "table: " }, // The first one has nobody who waits, because `wait` got no self
    { "an error nobody waits for is reported", "async.start(function() error('lost') end)", "test.lua:1: lost" },
    { "it says where it happened", "local function inner() error('lost') end async.start(function() inner() end)",
      "in upvalue 'inner'" },
    { "an error in the first task", "time.sleep(0) error('oh')", "test.lua:1: oh" },
    { "several tasks wait for one",
      "local t = async.start(function() time.sleep(0.01) return 5 end) local n = 0\n"
      "local function f() local v = t:wait() n = n + v end local a, b = async.start(f), async.start(f) a:wait() "
      "b:wait()\n"
      "assert(n == 10 and t:wait() == 5)",
      nullptr },

    { "tasks that never rest do not keep others from waking up",
      "local done local function again() if not done then async.start(again) end end again() time.sleep(0.01)\n"
      "done = true",
      nullptr },

    { "a task can be closed where it waits",
      "local closed = 0 local t = async.start(function()\n"
      "local x <close> = setmetatable({}, { __close = function() closed = closed + 1 end }) time.sleep(100) end)\n"
      "time.sleep(0) t:close() t:close() assert(closed == 1)\n"
      "local ok, e = pcall(t.wait, t) assert(not ok and e == 'task test.lua:1 was closed', e)",
      nullptr },
    { "a task that was closed first never starts",
      "local t = async.start(function() error('ran') end) t:close() time.sleep(0) time.sleep(0)", nullptr },
    { "who waits for a closed task goes on",
      "local t = async.start(time.sleep, 100) async.start(function() t:close() end)\n"
      "local ok, e = pcall(t.wait, t) assert(not ok and e:find('was closed'), e)",
      nullptr },
    { "who waits can be closed",
      "local t = async.start(time.sleep, 0.03) local w = async.start(function() t:wait() error('ran') end)\n"
      "time.sleep(0) w:close() t:wait()",
      nullptr },
    { "closing after it became ready",
      "local a = async.start(time.sleep, 0) local b\n"
      "async.start(function() time.sleep(0) b:close() end) b = async.start(function() time.sleep(0) error('ran') end)\n"
      "time.sleep(0.03)",
      nullptr },
    { "a task that closes itself ends where it waits",
      "local n, t = 0 t = async.start(function() t:close() n = 1 time.sleep(0) n = 2 end)\n"
      "assert(not pcall(t.wait, t) and n == 1)",
      nullptr },
    { "<close> closes a task",
      "local t do local x <close> = async.start(time.sleep, 100) t = x time.sleep(0) end\n"
      "assert(tostring(t):find('%(stopped%)'), tostring(t))",
      nullptr },
    { "a limit on the time, made of tasks",
      "local function limit(seconds, task)\n"
      "local timer <close> = async.start(function() time.sleep(seconds) task:close() end) return task:wait() end\n"
      "assert(limit(5, async.start(function() time.sleep(0.01) return 'done' end)) == 'done')\n"
      "local ok, e = pcall(limit, 0.01, async.start(time.sleep, 100)) assert(not ok and e:find('was closed'))",
      nullptr },
    { "an error while closing goes to who closes",
      "local t = async.start(function() local x <close> = setmetatable({}, { __close = function() error('x') end })\n"
      "time.sleep(100) end) time.sleep(0) local ok, e = pcall(t.close, t) assert(not ok and e == 'test.lua:1: x', e)",
      nullptr },
    { "tasks can close each other in circles",
      "local a, b local function f(other) local x <close> = setmetatable({}, { __close = function() other():close() "
      "end "
      "})\n"
      "time.sleep(100) end a = async.start(f, function() return b end) b = async.start(f, function() return a end)\n"
      "time.sleep(0) a:close() assert(not pcall(b.wait, b))",
      nullptr },
    { "waiting while a task closes is refused",
      "local e local t = async.start(function() local x <close> = setmetatable({}, { __close = function()\n"
      "_, e = pcall(time.sleep, 0) end }) time.sleep(100) end) time.sleep(0) t:close() assert(e:find('only in a "
      "task'))",
      nullptr },
    { "__close of a task that goes on may wait",
      "local n = 0 async.start(function() do local x <close> = setmetatable({}, { __close = function() time.sleep(0)\n"
      "n = 1 end }) end n = n + 1 end):wait() assert(n == 2)",
      nullptr },

    { "a task cannot wait for itself", "local t t = async.start(function() t:wait() end)", "cannot wait for itself" },
    { "tasks cannot wait in circles",
      "local a, b, c a = async.start(function() b:wait() end) b = async.start(function() c:wait() end)\n"
      "c = async.start(function() time.sleep(0) local ok, e = pcall(a.wait, a) assert(e:find('each other')) end)",
      nullptr },

    { "waiting works through coroutines",
      "local function numbers() return coroutine.wrap(function() for i = 1, 3 do time.sleep(0) coroutine.yield(i) end "
      "end) end\n"
      "local other = 0 async.start(function() for i = 1, 3 do other = other + 1 time.sleep(0) end end)\n"
      "local n = 0 for i in numbers() do n = n + i end assert(n == 6 and other == 3)",
      nullptr },
    { "through many of them, and pcall",
      "local function deep(n, x) if n == 0 then time.sleep(0) return x, test.work(1, 'a') end\n"
      "local co = coroutine.create(deep) local r = table.pack(coroutine.resume(co, n - 1, x)) assert(r[1], r[2])\n"
      "local ok, a, b = pcall(function() time.sleep(0) return r[2], r[3] end) assert(ok)\n"
      "return select(2, xpcall(function() time.sleep(0) return a, b end, print)) end\n"
      "local x, a = deep(20, 5) assert(x == 5 and a == 'A')",
      nullptr },
    { "an error after waiting in a coroutine",
      "local f = coroutine.wrap(function() time.sleep(0) error('inner') end) local ok, e = pcall(f)\n"
      "assert(not ok and e:find('inner')) local co = coroutine.create(function() time.sleep(0) error({}) end)\n"
      "ok, e = coroutine.resume(co) assert(ok == false and type(e) == 'table' and coroutine.status(co) == 'dead')",
      nullptr },
    { "closing a task closes the coroutines in it, the inner ones first",
      "local s = '' local function closer(name) return setmetatable({}, { __close = function() s = s .. name end }) "
      "end\n"
      "local t = async.start(function() local a <close> = closer('a') coroutine.wrap(function()\n"
      "local b <close> = closer('b') coroutine.resume(coroutine.create(function() local c <close> = closer('c')\n"
      "time.sleep(0) time.sleep(0) time.sleep(100) end)) end)() end)\n"
      "time.sleep(0.03) t:close() assert(s == 'cba', s)",
      nullptr },
    { "nobody else can resume a coroutine that waits",
      "local co, f = coroutine.create(function() return test.work(20, 'a') end)\n"
      "local t = async.start(function() return coroutine.resume(co) end) time.sleep(0)\n"
      "local ok, e = coroutine.resume(co, 1) assert(not ok and e:find('that waits'))\n"
      "ok, e = pcall(coroutine.close, co) assert(not ok and e:find('that waits'))\n"
      "local _, a = t:wait() assert(a == 'A' and coroutine.status(co) == 'dead')\n"
      "f = coroutine.wrap(function() time.sleep(0.01) return 7 end) t = async.start(f) time.sleep(0)\n"
      "ok, e = pcall(f) assert(not ok and e:find('that waits')) assert(t:wait() == 7)",
      nullptr },
    { "closing it as a variable only stops the task",
      "local co = coroutine.create(function() time.sleep(100) end)\n"
      "local t = async.start(function() return coroutine.resume(co) end) time.sleep(0)\n"
      "do local x <close> = co end t:close()",
      nullptr },
    { "nobody can resume or close the coroutine of a task",
      "local co local t = async.start(function() co = coroutine.running() time.sleep(0.01) return print, 2 end)\n"
      "time.sleep(0) for i = 1, 2 do local ok, e = coroutine.resume(co, 'x') assert(not ok and e:find('a task'))\n"
      "assert(not pcall(coroutine.close, co)) local a, b = t:wait() assert(a == print and b == 2) end",
      nullptr },
    { "a task that closes its own coroutine has ended",
      "assert(select('#', async.start(function() coroutine.close() end):wait()) == 0)", nullptr },
    { "yield with nobody there", "coroutine.yield()", "where nothing resumes it" },
    { "and its handlers run",
      "local n = 0 local t = async.start(function() local x <close> = setmetatable({}, { __close = function() n = 1 "
      "end "
      "})\ncoroutine.yield() end) assert(not pcall(t.wait, t) and n == 1)",
      nullptr },

    { "no waiting in table.sort", "table.sort({ 2, 1 }, function() time.sleep(0) end)", "works only in a task" },
    { "no waiting in string.gsub", "string.gsub('a', 'a', function() time.sleep(0) end)", "works only in a task" },
    { "not even in a coroutine in there",
      "string.gsub('a', 'a', function() coroutine.wrap(function() time.sleep(0) end)() end)", "works only in a task" },
    { "no waiting in a finalizer",
      "local e setmetatable({}, { __gc = function() _, e = pcall(time.sleep, 0) end }) collectgarbage()\n"
      "assert(e and e:find('only in a task'), e)",
      nullptr },
    { "waiting after a refusal", "pcall(table.sort, { 2, 1 }, function() time.sleep(0) end) time.sleep(0)", nullptr },

    { "work on another thread, meanwhile others run",
      "local n = 0 local t = async.start(function() while true do time.sleep(0) n = n + 1 end end)\n"
      "assert(test.work(50, 'abc') == 'ABC' and n > 0) t:close()",
      nullptr },
    { "work that fails", "local v, e = test.work(0, '') assert(v == nil and e.op == 'work')", nullptr },
    { "work that nobody waits for any more",
      "local t = async.start(test.work, 60000, 'abc') time.sleep(0.01) t:close()", nullptr },
    { "a lot of work",
      "local tasks = {} for i = 1, 500 do tasks[i] = async.start(test.work, i % 3, 'n' .. i) end\n"
      "for i = 1, 500, 2 do tasks[i]:close() end time.sleep(0)\n"
      "for i = 2, 500, 2 do assert(tasks[i]:wait() == 'N' .. i) end",
      nullptr },
    { "waiting without memory", "local v, e = test.no_memory() assert(v == nil and e.code == 'no_memory')", nullptr },
    { "a result without waiting", "assert(test.not_pending() == 5)", nullptr },
    { "waiting against the description", "test.wrongly_pending()", "something else than its description" },

    { "a negative time", "time.sleep(-1)", "-1 is no duration" },
    { "no number at all", "time.sleep(0/0)", "is no duration" },
    { "forever", "time.sleep(math.huge)", "inf is no duration" },
    { "start needs a function", "async.start('x')", "run must be function, got string" },
    { "start without anything", "async.start()", "run must be function, got no value" },
    { "wait needs a task", "async.start(print).wait({})", "self must be Task, got table" },
    { "wait takes nothing", "async.start(math.abs, 1):wait(1)", "Task:wait takes at most 0 arguments, got 1" },
    { "scripts cannot reach the metatables",
      "assert(getmetatable(async.start(math.abs, 1)) == 'Task' and getmetatable(coroutine.running()) == false)",
      nullptr },
};

static void check_scripts(void) {
    Running running;
    if (!start(&running, &LIMITS)) {
        check(false, "an app starts", host_error(running.host));
        return;
    }
    for (size_t i = 0; i < sizeof(SCRIPTS) / sizeof(SCRIPTS[0]); i++) {
        const char *expected = SCRIPTS[i].error;
        int         failures = run(&running, SCRIPTS[i].code);
        const char *error    = failures == 0 ? "no error" : host_error(running.host);
        check(failures == (expected != nullptr) && (expected == nullptr || strstr(error, expected) != nullptr),
              SCRIPTS[i].name, error);
    }
    lua_State  *L    = host_state(running.host);
    const char *code = "time.sleep(0)";
    bool        ok   = host_load(L, "@test.lua", code, strlen(code)) == HOST_OK &&
                       bind_call(L, &running.app, "outside", 0, 0) == HOST_ERROR;
    check(ok && strstr(host_error(running.host), "works only in a task") != nullptr, "no waiting outside of a task",
          host_error(running.host));
    check(lua_gettop(L) == 0 && running.app.call.used == 0, "nothing is left on the stack", "something is");
    stop(&running);
    check(g_existing == 0 && g_working == 0, "all operations are destroyed", "some are not");
}

// ---- Limits

static void check_limits(void) {
    static const HostLimits SHORT = { .memory_max = 32 << 20, .soft_ms = 60, .hard_ms = 20'000 };
    Running                 running;
    bool                    ok = start(&running, &SHORT);
    ok = ok && run(&running, "time.sleep(0.2) local t = async.start(test.work, 200, 'a') assert(t:wait() == 'A')") == 0;
    check(ok, "waiting does not count towards the limit", host_error(running.host));
    ok = run(&running, "for i = 1, 10 do async.start(function() local t = time.now()\n"
                       "while time.now() - t < 0.02 do end end) end") == 0;
    check(ok, "each task has a limit of its own", host_error(running.host));
    ok = run(&running, "local n = 0 local t = async.start(function() while true do n = n + 1 end end)\n"
                       "local o = async.start(function() time.sleep(0.01) return 1 end)\n"
                       "local ok, e = pcall(t.wait, t) assert(not ok and e == 'task test.lua:1 took too long', e)\n"
                       "assert(o:wait() == 1 and n > 0)") == 0;
    check(ok, "a slow task does not stop the others", host_error(running.host));
    ok = run(&running, "while true do end") == 1 && strstr(host_error(running.host), "took longer than 60 ms");
    check(ok, "a slow task that nobody waits for is reported", host_error(running.host));
    static const char *const HOSTILE[] = {
        "while true do pcall(function() time.sleep(0) while true do end end) end",
        "local f = coroutine.wrap(function() time.sleep(0) while true do end end) while true do pcall(f) end",
        "local function f() pcall(f) time.sleep(0) while true do end end f()",
        "local x <close> = setmetatable({}, { __close = function() while true do end end }) time.sleep(0) error('x')",
        "local x <close> = setmetatable({}, { __close = function() while true do end end }) coroutine.yield()",
        "local t = async.start(function() local x <close> = setmetatable({}, { __close = function() while true do end "
        "end "
        "})\ntime.sleep(100) end) time.sleep(0) while true do pcall(t.close, t) end",
        "while true do pcall(async.start, function() end) end",
        "local t = async.start(error) while true do pcall(t.close, t) end",
        ("local function again() async.start(function() time.sleep(0) again() end) end\n"
         "for i = 1, 50 do again() end time.sleep(0.02) function again() end while true do end"),
    };
    for (size_t i = 0; i < sizeof(HOSTILE) / sizeof(HOSTILE[0]); i++) {
        ULONGLONG since    = GetTickCount64();
        int       failures = run(&running, HOSTILE[i]);
        ULONGLONG ms       = GetTickCount64() - since;
        char      detail[100], name[40];
        snprintf(detail, sizeof(detail), "%d failures after %llu ms", failures, ms);
        snprintf(name, sizeof(name), "hostile task %zu is stopped", i + 1);
        check(failures > 0 && ms < 5'000, name, detail);
    }
    check(run(&running, "time.sleep(0)") == 0, "tasks still work afterwards", host_error(running.host));
    stop(&running);
}

// Everything that a task could still do while its app closes
static void check_closing(void) {
    static const HostLimits SHORT = { .memory_max = 32 << 20, .soft_ms = 60, .hard_ms = 20'000 };
    Running                 running;
    int                     finished = g_finished;
    bool                    ok =
        start(&running, &SHORT) &&
        begin(&running, "local function guard(f) return setmetatable({}, { __close = f }) end\n"
                        "local a = async.start(function() local x <close> = guard(function() count = (count or 0) "
                        "+ 1 end) test.work(60000, 'a') end)\n"
                        "async.start(function() local x <close> = guard(function() count = count + 1 end)\n"
                        "a:wait() end)\n"
                        "async.start(function() local x <close> = guard(function() while true do end end)\n"
                        "time.sleep(100) end)\n"
                        "async.start(function() local x <close> = guard(function()\n"
                        "_, refused = pcall(async.start, print) end) time.sleep(100) end)\n"
                        "time.sleep(100)");
    for (int i = 0; i < 3; i++) {
        scheduler_turn(&running.scheduler, false);
    }
    ok = ok && scheduler_turn(&running.scheduler, false) && running.scheduler.failures == 0;
    begin(&running, "error('a task that was never run')");
    ULONGLONG since = GetTickCount64();
    scheduler_close(&running.scheduler);
    lua_State *L = host_state(running.host);
    lua_getglobal(L, "refused");
    const char *refused = lua_tostring(L, -1);
    ok = ok && running.scheduler.failures == 1 && refused != nullptr && strstr(refused, "app is closing") != nullptr;
    lua_getglobal(L, "count");
    ok = ok && lua_tointeger(L, -1) == 2;
    check(ok && !scheduler_turn(&running.scheduler, true), "closing an app closes its tasks", host_error(running.host));
    host_destroy(running.host);
    app_close(&running.app);
    check(g_existing == 0 && g_finished == finished + 1 && GetTickCount64() - since < 5'000,
          "and its work ends early, before the app is gone", "it does not");
}

// ---- Resources

static void check_many(void) {
    constexpr int COUNT = HAS_ASAN ? 2'000 : 20'000;
    char          code[400], detail[100];
    Running       running;
    bool          ok = start(&running, &(HostLimits){ .memory_max = 256 << 20, .soft_ms = 10'000, .hard_ms = 20'000 });
    snprintf(code, sizeof(code),
             "local n, tasks = 0, {} for i = 1, %d do tasks[i] = async.start(function() time.sleep(i %% 7 / 1000)\n"
             "n = n + 1 end) end for i = 1, %d, 2 do tasks[i]:close() end time.sleep(0.05)\n"
             "for i = 2, %d, 2 do tasks[i]:wait() end assert(n == %d, n)",
             COUNT, COUNT, COUNT, COUNT / 2);
    ok = ok && run(&running, code) == 0;
    check(ok, "many tasks at once", host_error(running.host));
    ok            = run(&running, "collectgarbage() collectgarbage()") == 0;
    size_t before = host_memory(running.host); // The registry keeps its size, so the second round shows what is lost
    ok            = ok && run(&running, code) == 0 && run(&running, "collectgarbage() collectgarbage()") == 0;
    long long k   = ((long long)host_memory(running.host) - (long long)before) / 1024;
    snprintf(detail, sizeof(detail), "%lld KB are left", k);
    check(ok && k < 100, "tasks leave no memory behind when they end", detail);
    stop(&running);
}

static uint64_t processor_time(void) {
    FILETIME created, exited, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    return ((uint64_t)kernel.dwHighDateTime << 32 | kernel.dwLowDateTime) +
           ((uint64_t)user.dwHighDateTime << 32 | user.dwLowDateTime);
}

static void check_idle(void) {
    Running  running;
    bool     ok     = start(&running, &LIMITS);
    uint64_t before = processor_time();
    ok              = ok && run(&running, "async.start(test.work, 1000, 'a') time.sleep(1)") == 0;
    char detail[100];
    snprintf(detail, sizeof(detail), "%llu ms", (unsigned long long)(processor_time() - before) / 10'000);
    check(ok && processor_time() - before < 50 * 10'000, "a second of waiting costs no processor time", detail);
    stop(&running);
}

// Lua runs out of memory at every possible point
static void check_low_memory(void) {
    int  refused = 0, finished = 0;
    bool ok = true;
    for (size_t memory = 20 << 10; memory < 75 << 10; memory += 64) {
        Running running;
        if (start(&running, &(HostLimits){ .memory_max = memory, .soft_ms = 10'000, .hard_ms = 20'000 })) {
            int failures =
                run(&running, "local function f(n) local x <close> = setmetatable({}, { __close = function() "
                              "end })\nreturn coroutine.wrap(function() time.sleep(0) return test.work(0, "
                              "('x'):rep(n)) end)() end\n"
                              "for i = 1, 3 do local a, b = async.start(f, 900), async.start(f, 2000)\n"
                              "pcall(b.wait, b) local c <close> = async.start(f, 10) a:wait() end");
            refused += failures != 0;
            finished += failures == 0;
            ok = ok && running.app.call.used == 0 && lua_gettop(host_state(running.host)) == 0;
        } else {
            refused++;
        }
        stop(&running);
        ok = ok && g_existing == 0;
    }
    char text[100];
    snprintf(text, sizeof(text), "little memory: %d times refused, %d times enough", refused, finished);
    check(ok && refused > 0 && finished > 0, text, "something was left behind");
}

static void check_cycles(void) {
    constexpr int COUNT  = HAS_ASAN ? 300 : 10'000;
    Growth        growth = {};
    bool          ok     = true;
    for (int i = 0; i < COUNT && ok; i++) {
        Running running;
        ok = start(&running, &LIMITS) &&
             begin(&running, "async.start(time.sleep, 100) async.start(test.work, 100, 'a')\n"
                             "async.start(function() end):wait()");
        for (int j = 0; j < 3; j++) {
            ok = scheduler_turn(&running.scheduler, false) && ok;
        }
        stop(&running);
        growth_note(&growth, i, COUNT);
    }
    growth_check(&growth, ok && g_existing == 0, COUNT, "apps with tasks");
}

int main(void) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    check_timers();
    check_scripts();
    check_limits();
    check_closing();
    check_many();
    check_idle();
    check_low_memory();
    check_cycles();
    return test_end();
}
