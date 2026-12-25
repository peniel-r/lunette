// Functions of scripts that modules call later, and what keeps an app running
#include "script_test.h"

// ---- A module that keeps functions

static Callback g_kept[100];
static int      g_count, g_turns;

static CallStatus keep(Call *call) {
    if (call->arguments[1].kind != VALUE_NONE && call->arguments[1].boolean) {
        return call_fail(call, "invalid", "keep", "as you wish");
    }
    g_kept[g_count++] = call->arguments[0].callback;
    return CALL_OK;
}

static CallStatus keep_tree(Call *call) {
    const Value *fields = call->arguments[0].list.items;
    for (;; fields = fields[1].list.items) {
        g_kept[g_count++] = fields[0].callback;
        if (fields[1].kind == VALUE_NONE) {
            return CALL_OK;
        }
    }
}

static CallStatus post(Call *call) {
    for (int i = 0; i < g_count; i++) {
        event_post(call->app, g_kept[i], &call->arguments[0]);
    }
    return CALL_OK;
}

static CallStatus post_number(Call *call) {
    return post(call);
}

static CallStatus release(Call *call) {
    while (g_count > 0) {
        callback_release(call->app, g_kept[--g_count]);
        callback_release(call->app, g_kept[g_count]); // Twice must not matter
    }
    return CALL_OK;
}

static CallStatus hold(Call *call) {
    loop_hold(call->app->loop, call->arguments[0].boolean ? 1 : -1);
    return CALL_OK;
}

// As if Windows ran a loop of its own because a menu is open
static void pump(void) {
    MSG message;
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        DispatchMessageW(&message);
    }
}

static App *g_app;

static void CALLBACK run_modal_loop(HWND, UINT, UINT_PTR timer, DWORD) {
    KillTimer(nullptr, timer);
    for (ULONGLONG end = GetTickCount64() + 300; GetTickCount64() < end; g_turns++) {
        loop_turn(g_app->loop);
        Sleep(5);
    }
}

static CallStatus modal(Call *call) {
    g_app = call->app;
    loop_set_pump(call->app->loop, pump);
    SetTimer(nullptr, 0, 10, run_modal_loop);
    return CALL_OK;
}

static void do_nothing(void *) {}

static const ObjectType TOOL = { .name = "Tool", .destroy = do_nothing };
static int              g_object;

static CallStatus tool(Call *call) {
    return call_return_object(call, &TOOL, &g_object);
}

static CallStatus with_tool(Call *call) {
    callback_release(call->app, 0);
    return call->arguments[0].object == &g_object ? CALL_OK : call_misuse(call, "it is gone");
}

static const Function FUNCTIONS[] = {
    { "keep", keep, "run: function, fail?: boolean", "error", nullptr, "." },
    { "keep_tree", keep_tree, "tree: Tree", "", nullptr, "." },
    { "post", post, "text?: string", "", nullptr, "." },
    { "post_number", post_number, "number: number", "", nullptr, "." },
    { "release", release, "", "", nullptr, "." },
    { "hold", hold, "on: boolean", "", nullptr, "." },
    { "modal", modal, "", "", nullptr, "." },
    { "tool", tool, "", "Tool", nullptr, "." },
    { "with_tool", with_tool, "tool: Tool, run: function", "", nullptr, "." },
};
static const Module TEST_MODULE = {
    .name           = "test",
    .types          = (const ObjectType *const[]){ &TOOL, nullptr },
    .records        = (const RecordType[]){ { "Tree", "run: function, inside?: Tree", "." }, {} },
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};

static const Script SCRIPTS[] = {
    { "a function is called later, as a task that can wait",
      "local got test.keep(function(t) time.sleep(0.01) got = t end) test.post('a\\0b') assert(got == nil)\n"
      "time.sleep(0.1) assert(got == 'a\\0b') test.release()",
      nullptr },
    { "a number, and nothing",
      "local n, got = 0 test.keep(function(...) n = n + select('#', ...) got = ... end) test.post_number(2.5) "
      "time.sleep(0.01)\n"
      "assert(n == 1 and got == 2.5) test.post() time.sleep(0.01) assert(n == 2 and got == nil) test.release()",
      nullptr },
    { "events keep their order",
      "local all = {} for i = 1, 3 do test.keep(function(t) all[#all + 1] = t .. i end) end test.post('a') "
      "test.post('b')\n"
      "time.sleep(0.01) assert(table.concat(all, ' ') == 'a1 a2 a3 b1 b2 b3', table.concat(all, ' ')) test.release()",
      nullptr },
    { "functions in records",
      "local n = 0 local function f() n = n + 1 end\n"
      "test.keep_tree { run = f, inside = { run = f, inside = { run = f } } } test.post() time.sleep(0.01)\n"
      "assert(n == 3) test.release()",
      nullptr },
    { "after the release nothing is called",
      "local n = 0 test.keep(function() n = n + 1 end) test.post() test.release() time.sleep(0.01) assert(n == 0)",
      nullptr },
    { "functions are forgotten after the release, after a failure and after a mistake",
      "local weak = setmetatable({}, { __mode = 'k' })\n"
      "local function new() local up = {} local f = function() return up end weak[f] = true return f end\n"
      "for i = 1, 200 do test.keep(new()) test.release() assert(not test.keep(new(), true)) assert(not "
      "pcall(test.keep, new(), 3))\n"
      "assert(not pcall(test.keep_tree, { run = new(), inside = { run = new(), inside = 5 } })) end\n"
      "time.sleep(0.01) collectgarbage() collectgarbage() assert(next(weak) == nil)",
      nullptr },
    { "the collector goes on afterwards",
      "pcall(test.keep_tree, { run = print, inside = 5 }) time.sleep(0.01) assert(collectgarbage('isrunning'))\n"
      "test.keep(print) assert(collectgarbage('isrunning')) test.release()",
      nullptr },
    { "a finalizer cannot close what was read already",
      "for i = 1, 3000 do local t = test.tool() setmetatable({}, { __gc = function() t:close() end })\n"
      "test.with_tool(test.tool(), function() return i end) end",
      nullptr },
    { "a hold keeps the app running",
      "local ended test.hold(true) test.keep(function() ended = true test.hold(false) end)\n"
      "async.start(function() time.sleep(0.05) test.post() end)",
      nullptr },
    { "tasks go on while Windows runs a loop of its own",
      "local n = 0 local t = async.start(function() while true do time.sleep(0.01) n = n + 1 end end) test.release()\n"
      "test.keep(function() n = n + 1000 end) test.modal() time.sleep(0.05) test.post() time.sleep(0.1) assert(n > "
      "1003, n) t:close() test.release()",
      nullptr },
    { "an error in it is logged, and counts",
      "test.keep(function() error('oh') end) test.post() time.sleep(0.01) test.release()", "oh" },
};

int main(void) {
    static const Module *const ALL[]   = { &ASYNC_MODULE, &TEST_MODULE, &TIME_MODULE };
    static const Package       PACKAGE = { .name = "test" };
    Running                    running;
    if (running_start_with(&running, &PACKAGE, ALL, 3)) {
        running_check(&running, SCRIPTS, sizeof(SCRIPTS) / sizeof(SCRIPTS[0]));
        check(g_turns > 0, "the loop of Windows was there", "it was not");
        running_run(&running, "test.keep(print) test.post()"); // Neither released nor run
    }
    running_stop(&running);
    return test_end();
}
