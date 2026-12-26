// Arenas, handles, descriptions of functions, and what scripts can do with them
#include "bind/bind.h"
#include "modules/modules.h"
#include "kernel/reference.h"
#include "test.h"

#include <stdlib.h>

// ---- Arena

static void check_arena(void) {
    Arena arena;
    bool  ok = arena_create(&arena, 100'000);
    char *a  = arena_push(&arena, 3, 1);
    int  *b  = arena_push(&arena, sizeof(int), alignof(int));
    char *c  = arena_push(&arena, 10, 4096);
    ok       = ok && a != nullptr && b != nullptr && c != nullptr && (uintptr_t)b % alignof(int) == 0;
    check(ok && (uintptr_t)c % 4096 == 0 && (char *)b >= a + 3 && c >= (char *)(b + 1), "blocks are aligned and apart",
          "they are not");

    size_t mark = arena.used;
    char  *d    = arena_push(&arena, 90'000, 1);
    memset(d, 'x', 90'000);
    char *too_much = arena_push(&arena, 90'000, 1);
    arena_reset(&arena, mark);
    char *again = arena_push(&arena, 90'000, 1);
    check(too_much == nullptr && again == d && again[0] == 0 && again[89'999] == 0,
          "a full arena says so, and memory is zero after a reset", "it does not");
    check(arena_push(&arena, SIZE_MAX, 1) == nullptr && arena_push(&arena, SIZE_MAX - 4096, 4096) == nullptr,
          "absurd sizes are refused", "they are not");
    Arena none;
    check(!arena_create(&none, SIZE_MAX), "an absurd arena is refused", "it is not");
    arena_destroy(&none);
    arena_destroy(&arena);
}

// ---- Handles

static int g_destroyed[8], g_destroyed_count;

static void note_destroyed(void *object) {
    g_destroyed[g_destroyed_count++ % 8] = *(int *)object;
}

static const ObjectType NUMBER = { .name = "Number", .destroy = note_destroyed },
                        OTHER  = { .name = "Other", .destroy = note_destroyed };

static Handles g_family;

static void destroy_child(void *object) { // Like a window that closes what is in it
    handles_close(&g_family, *(Handle *)object);
}

static void check_handles(void) {
    Handles handles   = {};
    int     values[3] = { 1, 2, 3 };
    Handle  h[3], reused;
    bool    ok = true;
    for (int i = 0; i < 3; i++) {
        ok = handles_add(&handles, &NUMBER, &values[i], &h[i]) && ok;
    }
    check(ok && handles_get(&handles, h[1], &NUMBER) == &values[1] && handles_get(&handles, h[1], &OTHER) == nullptr,
          "a handle gives its object, and only as its type", "it does not");
    ok = handles_close(&handles, h[1]) && !handles_close(&handles, h[1]);
    ok = handles_add(&handles, &NUMBER, &values[2], &reused) && ok;
    check(ok && reused.index == h[1].index && handles_get(&handles, h[1], &NUMBER) == nullptr,
          "an old handle does not reach what took its place", "it does");
    Handle wrong[] = { {}, { 1'000'000, 1 }, { UINT32_MAX, UINT32_MAX }, { h[0].index, h[0].generation + 1 } };
    ok             = true;
    for (size_t i = 0; i < 4; i++) {
        ok = ok && handles_get(&handles, wrong[i], &NUMBER) == nullptr && !handles_close(&handles, wrong[i]);
    }
    check(ok, "made-up handles give nothing", "they do");
    g_destroyed_count = 0;
    handles_close_all(&handles);
    check(g_destroyed_count == 3 && g_destroyed[0] == 3 && g_destroyed[1] == 3 && g_destroyed[2] == 1,
          "the newest object goes first", "it does not");

    Handle children[100], parents[100];
    ok = true;
    for (int i = 0; i < 100; i++) {
        ok = handles_add(&g_family, &NUMBER, &values[0], &children[i]) && ok;
        ok = handles_add(&g_family, &(const ObjectType){ .name = "Parent", .destroy = destroy_child }, &children[i],
                         &parents[i]) &&
             ok;
    }
    g_destroyed_count = 0;
    handles_close_all(&g_family);
    check(ok && g_destroyed_count == 100 && g_family.count == 0, "an object may close others when it goes",
          "it breaks the table");
}

// Random operations against a simple list
static void check_handles_at_random(void) {
    constexpr int LIVE_MAX = 500;
    static Handle live[LIVE_MAX], dead[LIVE_MAX];
    static int    values[LIVE_MAX];
    static int   *objects[LIVE_MAX];
    Handles       handles = {};
    int           count = 0, dead_count = 0;
    uint32_t      random = 12345;
    bool          ok     = true;
    for (int i = 0; i < 200'000 && ok; i++) {
        random   = random * 1664525 + 1013904223;
        int pick = (int)(random >> 8) % LIVE_MAX;
        if (count < LIVE_MAX && (count == 0 || pick % 2 == 0)) {
            objects[count] = &values[pick];
            ok             = handles_add(&handles, &NUMBER, objects[count], &live[count]);
            count++;
        } else {
            pick %= count;
            ok = handles_get(&handles, live[pick], &NUMBER) == objects[pick] && handles_close(&handles, live[pick]);
            dead[dead_count++ % LIVE_MAX] = live[pick];
            count--;
            live[pick]    = live[count];
            objects[pick] = objects[count];
        }
        ok = ok && handles.count == (uint32_t)count;
        ok = ok && (dead_count == 0 ||
                    handles_get(&handles, dead[(uint32_t)i % (uint32_t)(dead_count < LIVE_MAX ? dead_count : LIVE_MAX)],
                                &NUMBER) == nullptr);
    }
    check(ok, "200,000 random operations", "the table is wrong");
    handles_close_all(&handles);
}

// ---- Errors from Windows

static void check_errors(void) {
    Error error = {};
    bool  ok    = !error_set_os(&error, "open", ERROR_FILE_NOT_FOUND) && strcmp(error.code, "not_found") == 0;
    ok          = ok && error.os == ERROR_FILE_NOT_FOUND && error.message[0] != 0;
    error_set_os(&error, "open", 0x80070005); // E_ACCESSDENIED
    ok = ok && strcmp(error.code, "denied") == 0;
    error_set_os(&error, "open", 0xDEADBEEF);
    ok = ok && strcmp(error.code, "failed") == 0 && strstr(error.message, "DEADBEEF") != nullptr;
    char text[400];
    for (uint32_t i = 0; i < 16'000; i++) { // Every message of the system has to fit
        error_set_os(&error, "x", i);
        ok = ok && strlen(error.message) < sizeof(error.message);
    }
    snprintf(text, sizeof(text), "%s %s", error.code, error.message);
    check(ok, "errors from Windows get a code and a text", text);
}

// ---- Descriptions

static CallStatus do_nothing(Call *) {
    return CALL_OK;
}

static void check_descriptions(void) {
    static const ObjectType *const TYPES[]    = { &NUMBER, nullptr };
    static const ObjectType        OTHER      = { .name = "Used" };
    static const ObjectType *const USES[]     = { &OTHER, nullptr };
    static const RecordType        RECORDS[]  = { { "Item", "name: string, inside?: Item[]", "." },
                                                  { "Bad", "name: text", "." },
                                                  { "Empty", "", "." },
                                                  { "End", "name: string,", "." },
                                                  { "Late", "run: function", "." },
                                                  { "Tree", "size: number|string, ...: Tree", "." },
                                                  { "Middle", "...: string, size: number", "." },
                                                  { "Lists", "...: string[]", "." },
                                                  { "Calls", "...: function", "." },
                                                  {} };
    static const Module            MODULE     = { .name = "test", .types = TYPES, .uses = USES, .records = RECORDS };
    static const char *const       RIGHT[][3] = {
        { "f", "", "" },
        { "f", "a: string", "string" },
        { "Number:f", " a : integer , b? : Number ", "Number? | error" },
        { "f", "a: boolean, b: number", "error" },
        { "f", "", "later" },
        { "f", "", " later  Number? | error" },
        { "f", "a: string[], b?: Item[]", "integer{}? | error" },
        { "f", "a: Item, b: Number[]", "Item" },
        { "f", "a: Used[]", "Used" },
        { "f", "a: string[][], b?: function, c?: Late", "integer[][]" },
        { "f", "a: Tree, b?: number|string", "Tree{}" },
    };
    static const char *const WRONG[][3] = {
        { "", "", "" },
        { "1f", "", "" },
        { "f g", "", "" },
        { "Other:f", "", "" },
        { "Used:f", "", "" }, // Its own module has the methods
        { "string:f", "", "" },
        { "Number:", "", "" },
        { ":f", "", "" },
        { "f", "a", "" },
        { "f", "a:", "" },
        { "f", ":string", "" },
        { "f", "a: text", "" },
        { "f", "a: string,", "" },
        { "f", "a: string,,b: string", "" },
        { "f", ",", "" },
        { "f", "a?: string, b: string", "" },
        { "f", "a: string b: string", "" },
        { "f", "a:string,b:string,c:string,d:string,e:string,f:string,g:string,h:string,i:string", "" },
        { "f", "", "?" },
        { "f", "", "text" },
        { "f", "", "| error" },
        { "f", "", "string |" },
        { "f", "", "string | nil" },
        { "f", "", "string | error | error" },
        { "f", "", "error | error" },
        { "f", "", "later later" },
        { "f", "", "laterstring" },
        { "f", "...: string", "" },
        { "f", "...: any, a: string", "" },
        { "f", "...: any", "" }, // Lua values, although the function belongs to a module
        { "f", "a: any", "" },
        { "f", "a: any[]", "" },
        { "f", "a: function[]", "" },
        { "f", "", "function" },
        { "f", "a: string[][][]", "" },
        { "f", "a: string{}[]", "" },
        { "f", "a: []", "" },
        { "f", "a: Bad", "" },
        { "f", "a: Empty", "" },
        { "f", "a: End", "" },
        { "f", "a: Middle", "" },
        { "f", "a: Lists", "" },
        { "f", "a: Calls", "" },
        { "f", "a: string|number", "" },
        { "f", "a: number|string[]", "" },
        { "f", "", "number|string" },
        { "f", "", "Bad[]" },
        { "f", "", "any" },
    };
    Signature signature;
    Error     error;
    Arena     arena;
    if (!arena_create(&arena, 1 << 20)) {
        check(false, "descriptions", "no memory");
        return;
    }
    Records records = { .arena = &arena };
    for (size_t i = 0; i < sizeof(RIGHT) / sizeof(RIGHT[0]); i++) {
        Function function = { RIGHT[i][0], do_nothing, RIGHT[i][1], RIGHT[i][2], nullptr, "Help." };
        if (!signature_parse(&MODULE, &function, &records, &signature, &error)) {
            check(false, "a right description is accepted", RIGHT[i][1]);
        }
    }
    Function function = { "Number:f", do_nothing, " a : integer , b? : Number ", "Number? | error", nullptr, "Help." };
    bool     ok = signature_parse(&MODULE, &function, &records, &signature, &error) && signature.count == 3 &&
                  signature.is_method && text_equals(signature.name, "f") &&
                  text_equals(signature.parameters[1].name, "a") && signature.parameters[1].kind == VALUE_INTEGER &&
                  text_equals(signature.parameters[2].name, "b") && signature.parameters[2].optional &&
                  signature.parameters[2].type == &NUMBER && signature.can_fail && signature.result.optional &&
                  signature.result.type == &NUMBER;
    check(ok, "a description is understood", "it is not");
    for (size_t i = 0; i < sizeof(WRONG) / sizeof(WRONG[0]); i++) {
        char     text[200];
        Function wrong = { WRONG[i][0], do_nothing, WRONG[i][1], WRONG[i][2], nullptr, "Help." };
        snprintf(text, sizeof(text), "a wrong description is refused: %s(%s) %s", WRONG[i][0], WRONG[i][1],
                 WRONG[i][2]);
        records.first = nullptr; // Parsed only once, so a wrong one would count as known
        check(!signature_parse(&MODULE, &wrong, &records, &signature, &error), text, "it is accepted");
    }
    arena_destroy(&arena);
}

// ---- A module for the tests

static CallStatus test_echo(Call *call) {
    Text  text = call->arguments[0].text;
    char *copy = arena_push(&call->app->call, text.length + 1, 1);
    if (copy == nullptr) {
        return call_misuse(call, "too long");
    }
    memcpy(copy, text.data, text.length);
    call->result = (Value){ .kind = VALUE_TEXT, .text = { copy, text.length } };
    return CALL_OK;
}

static CallStatus test_kinds(Call *call) {
    static char  text[100];
    const Value *a = call->arguments;
    snprintf(text, sizeof(text), "%d %lld %g %s", a[0].boolean, (long long)a[1].integer, a[2].number,
             a[3].kind == VALUE_NONE ? "none" : "given");
    call->result = (Value){ .kind = VALUE_TEXT, .text = text_of(text) };
    return CALL_OK;
}

static CallStatus test_fail(Call *call) {
    return call_fail_os(call, "open", ERROR_FILE_NOT_FOUND);
}

static CallStatus test_block(Call *call) {
    static char *block; // Nobody owns it if Lua cannot take it, so the next call uses it again
    block = block != nullptr ? block : malloc(1001);
    if (block == nullptr) {
        return call_fail(call, "no_memory", "test", "no memory");
    }
    memset(block, 'b', 1000);
    block[1000]  = 0;
    call->result = (Value){ .kind = VALUE_BLOCK, .block = { &block, 1000 } };
    return CALL_OK;
}

// Gives its argument back, whatever it is
static CallStatus test_same(Call *call) {
    call->result = call->arguments[0];
    return CALL_OK;
}

// A list of records, one with a field of another kind than described
static CallStatus test_records(Call *call) {
    Value *items  = arena_push(&call->app->call, 2 * sizeof(Value), alignof(Value));
    Value *fields = arena_push(&call->app->call, 10 * sizeof(Value), alignof(Value));
    if (items == nullptr || fields == nullptr) {
        return call_misuse(call, "too much");
    }
    fields[0]    = value_text(text_of("first"));
    fields[5]    = call->arguments[0].boolean ? value_integer(5) : value_text(text_of("second"));
    fields[6]    = value_integer(7);
    items[0]     = value_list(VALUE_RECORD, fields, 5);
    items[1]     = value_list(VALUE_RECORD, fields + 5, 5);
    call->result = value_list(VALUE_LIST, items, 2);
    return CALL_OK;
}

typedef struct {
    App *app;
} Tool;

static CallStatus test_wrong_result(Call *call) {
    call->result = (Value){ .kind = VALUE_INTEGER, .integer = 1 };
    return CALL_OK;
}

static const RecordType TEST_RECORDS[] = {
    { "Thing", "name: string, size?: integer, tags?: string[], inside?: Thing[], notes?: number{}", "." },
    { "Holder", "buffer: Tool", "." },
    { "Tree", "name?: string, size?: number|string, ...: Tree", "." },
    {},
};
static void destroy_tool(void *object) {
    app_free(((Tool *)object)->app, object, sizeof(Tool));
}
static const ObjectType        TOOL         = { .name = "Tool", .destroy = destroy_tool };
static const ObjectType *const TEST_TYPES[] = { &TOOL, nullptr };

static CallStatus test_tool(Call *call) {
    Tool *tool = app_allocate(call->app, sizeof(*tool));
    if (tool == nullptr) {
        return call_misuse(call, "no memory");
    }
    tool->app = call->app;
    return call_return_object(call, &TOOL, tool);
}

static CallStatus test_holds(Call *call) {
    const Value *field = &call->arguments[0].list.items[0];
    call->result       = value_boolean(((Tool *)field->object)->app == call->app);
    return CALL_OK;
}

static const Function TEST_FUNCTIONS[] = {
    { "thing", test_same, "thing: Thing", "Thing", nullptr, "." },
    { "tree", test_same, "tree: Tree", "Tree", nullptr, "." },
    { "size", do_nothing, "size: number|string", "", nullptr, "." },
    { "things", test_same, "things: Thing[]", "Thing[]", nullptr, "." },
    { "texts", test_same, "texts: string[]", "string[]", nullptr, "." },
    { "rows", test_same, "rows: string[][]", "string[][]", nullptr, "." },
    { "map", test_same, "map: string{}", "string{}", nullptr, "." },
    { "records", test_records, "wrong: boolean", "Thing[]", nullptr, "." },
    { "tool", test_tool, "", "Tool", nullptr, "." },
    { "holds", test_holds, "holder: Holder", "boolean", nullptr, "." },
    { "echo", test_echo, "text: string", "string", nullptr, "." },
    { "kinds", test_kinds, "a: boolean, b: integer, c: number, d?: string", "string", nullptr, "." },
    { "fail", test_fail, "", "string | error", nullptr, "." },
    { "nothing", do_nothing, "", "", nullptr, "." },
    { "try", do_nothing, "", "error", nullptr, "." },
    { "maybe", do_nothing, "", "string?", nullptr, "." },
    { "block", test_block, "", "string | error", nullptr, "." },
    { "wrong_result", test_wrong_result, "", "string", nullptr, "." },
    { "granted", do_nothing, "", "", "test.granted", "." },
    { "denied", do_nothing, "", "", "test.denied", "." },
};
static const Module TEST_MODULE = {
    .name           = "test",
    .types          = TEST_TYPES,
    .records        = TEST_RECORDS,
    .functions      = TEST_FUNCTIONS,
    .function_count = sizeof(TEST_FUNCTIONS) / sizeof(TEST_FUNCTIONS[0]),
};

static const HostLimits    LIMITS    = { .memory_max = 32 << 20, .soft_ms = 10'000, .hard_ms = 20'000 };
static const Grant         GRANTS[]  = { { .capability = "other" }, { .capability = "test.granted", .is_all = true } };
static const Package       PACKAGE   = { .name = "test", .grants = GRANTS, .grant_count = 2 };
static const Package       NOTHING   = { .name = "test" };
static const Module *const ALL[]     = { &TEST_MODULE, &BUFFER_MODULE, &LOG_MODULE, &JSON_MODULE };
constexpr size_t           ALL_COUNT = sizeof(ALL) / sizeof(ALL[0]);

typedef struct {
    App       app;
    Host     *host;
    Scheduler scheduler;
} Running;

static bool start(Running *running) {
    Error error   = {};
    running->host = nullptr;
    bool ok       = app_open(&running->app, &PACKAGE) && (running->host = host_create(&LIMITS)) != nullptr;
    scheduler_open(&running->scheduler, running->host, &running->app);
    ok = ok && bind_modules(&running->scheduler, ALL, ALL_COUNT, &error);
    if (!ok) {
        printf("FAIL  start: %s\n", error.message);
    }
    return ok;
}

static void stop(Running *running) {
    host_destroy(running->host);
    app_close(&running->app);
}

static HostStatus run(Running *running, const char *code) {
    lua_State *L      = host_state(running->host);
    HostStatus status = host_load(L, "@test.lua", code, strlen(code));
    return status == HOST_OK ? bind_call(L, &running->app, "main", 0, 0) : status;
}

static const struct {
    const char *name, *code, *error; // nullptr: it must work
} SCRIPTS[] = {
    { "text goes both ways, with zeros in it", "assert(test.echo('a\\0b') == 'a\\0b' and test.echo('') == '')",
      nullptr },
    { "every kind of argument",
      "assert(test.kinds(true, 3, 1.5) == '1 3 1.5 none')\n"
      "assert(test.kinds(false, 3.0, 2, 'x') == '0 3 2 given')\n"
      "assert(test.kinds(false, -1, 2, nil) == '0 -1 2 none')",
      nullptr },
    { "no result is no value", "assert(select('#', test.nothing()) == 0)", nullptr },
    { "a function that only can fail gives true", "assert(test.try() == true)", nullptr },
    { "an optional result can be nil", "assert(select('#', test.maybe()) == 1 and test.maybe() == nil)", nullptr },
    { "a failure gives nil and an error",
      "local v, e = test.fail() assert(v == nil and e.code == 'not_found' and e.op == 'open' and e.os == 2)\n"
      "assert(tostring(e):find('^open: .+ %(not_found%)$'), tostring(e))",
      nullptr },
    { "a block becomes text", "assert(test.block() == ('b'):rep(1000))", nullptr },
    { "assert shows the error", "assert(test.fail())", "(not_found)" },
    { "a wrong result is caught", "test.wrong_result()", "test.lua:1: test.wrong_result returned something else" },
    { "records go both ways",
      "local t = test.thing { name = 'a', size = 3, tags = { 'x', 'y' }, notes = { b = 1.5, c = 2 },\n"
      "inside = { { name = 'b', inside = {} }, { name = 'c' } } }\n"
      "assert(t.name == 'a' and t.size == 3 and #t.tags == 2 and t.tags[2] == 'y' and t.notes.b == 1.5)\n"
      "assert(#t.inside == 2 and t.inside[1].name == 'b' and #t.inside[1].inside == 0 and t.inside[2].size == nil)",
      nullptr },
    { "lists and maps go both ways",
      "assert(#test.texts {} == 0 and test.texts({ 'a', 'b' })[2] == 'b')\n"
      "local m = test.map { a = 'x', ['b\\0'] = '' } assert(m.a == 'x' and m['b\\0'] == '' and next(test.map {}) == "
      "nil)",
      nullptr },
    { "lists of lists go both ways",
      "local r = test.rows { { 'a', 'b' }, {}, { 'c' } } assert(#r == 3 and r[1][2] == 'b' and #r[2] == 0 and r[3][1] "
      "== "
      "'c')",
      nullptr },
    { "a wrong value in a list of lists", "test.rows { { 'a' }, { 'b', 3 } }",
      "rows[2][2] must be string, got number" },
    { "a list instead of a list of lists", "test.rows { 'a' }", "rows[1] must be string[], got string" },
    { "records as a result", "local r = test.records(false) assert(#r == 2 and r[2].size == 7 and r[1].size == nil)",
      nullptr },
    { "a field that is not what its description says", "test.records(true)", "a field returned something else" },
    { "a field that does not exist", "test.thing { name = 'a', sise = 3 }",
      "bad argument #1 to 'thing' (thing has no field 'sise')" },
    { "a field with a number as its key", "test.thing { name = 'a', 3 }", "thing has no field 'number'" },
    { "a missing field", "test.thing { size = 3 }", "thing.name must be string, got nil" },
    { "a wrong field", "test.thing { name = 'a', size = 1.5 }",
      "thing.size must be integer, got a number with a fraction" },
    { "a wrong field deep inside",
      "test.things { { name = 'a' }, { name = 'b', inside = { { name = 'c', tags = { 'd', 4 } } } } }",
      "things[2].inside[1].tags[2] must be string, got number" },
    { "a wrong value in a map", "test.thing { name = 'a', notes = { b = 'c' } }", "thing.notes.b must be number" },
    { "a number as a key of a map", "test.map { 'a' }", "map must have texts as keys" },
    { "no table at all", "test.thing(3)", "thing must be Thing, got number" },
    { "no list at all", "test.texts('a')", "texts must be string[], got string" },
    { "a list with a gap", "test.texts { 'a', nil, 'c' }", "bad argument #1 to 'texts' (texts" },
    { "a list with other keys", "test.texts { 'a', b = 'c' }", "texts must be a list, without other keys" },
    { "a table that contains itself", "local t = { name = 'a' } t.inside = { t } test.thing(t)",
      "too many tables in each other" },
    { "metamethods play no part",
      "assert(not pcall(test.thing, setmetatable({}, { __index = function() return 'a' end })))", nullptr },
    { "a record with others in its list",
      "local t = test.tree { name = 'a', { name = 'b' }, { size = 2, {}, { name = 'c' } } }\n"
      "assert(#t == 2 and t.name == 'a' and t[1].name == 'b' and #t[1] == 0 and t[2].size == 2 and #t[2] == 2)\n"
      "assert(t[2][2].name == 'c' and t[2]['...'] == nil and next(test.tree {}) == nil)",
      nullptr },
    { "a wrong value in the list of a record", "test.tree { {}, { {}, 'a' } }", "tree[2][2] must be Tree, got string" },
    { "a wrong field in the list of a record", "test.tree { {}, { { name = 3 } } }",
      "tree[2][1].name must be string, got number" },
    { "a gap in the list of a record", "test.tree { {}, nil, {} }", "bad argument #1 to 'tree' (tree" },
    { "a key of the list that is not its next number", "test.tree { [2] = {} }",
      "tree has values in its list that are not from 1 on without gaps" },
    { "a fraction as a key of a record", "test.tree { [1.5] = {} }",
      "tree has values in its list that are not from 1 on without gaps" },
    { "a field with the name of the list", "test.tree { ['...'] = {} }", "tree has no field '...'" },
    { "a record whose list contains itself", "local t = {} t[1] = t test.tree(t)", "too many tables in each other" },
    { "a number or a text",
      "local t = test.tree { size = 'grow' } assert(t.size == 'grow') assert(test.tree { size = 1.5 }.size == 1.5)\n"
      "assert(test.tree { size = '10' }.size == '10') test.size(1) test.size('a')",
      nullptr },
    { "neither a number nor a text", "test.tree { size = true }", "tree.size must be number|string, got boolean" },
    { "no number and no text", "test.size()", "size must be number|string, got no value" },
    { "an object in a record", "assert(test.holds { buffer = test.tool() })", nullptr },
    { "a closed object in a record", "local t = test.tool() t:close() test.holds { buffer = t }",
      "holder.buffer must be Tool, got Tool" },
    { "an object of another kind in a record", "test.holds { buffer = buffer.new('u8', 1) }",
      "holder.buffer must be Tool, got Buffer" },
    { "a finalizer cannot close what was read already",
      "for i = 1, 3000 do local t = test.tool() setmetatable({}, { __gc = function() t:close() end })\n"
      "test.holds { buffer = test.tool() } end",
      nullptr },

    { "JSON is read",
      "local v = assert(json.parse(' {\"a\" : [1, -2.5e1, true, false, \"x\"], \"b\": {}, \"c\": null} '))\n"
      "assert(#v.a == 5 and v.a[1] == 1 and math.type(v.a[1]) == 'integer' and v.a[2] == -25.0 and v.a[3] == true)\n"
      "assert(v.a[4] == false and v.a[5] == 'x' and next(v.b) == nil and v.c == nil)\n"
      "assert(json.parse('9223372036854775807') == math.maxinteger and json.parse('9223372036854775808') == 2^63)\n"
      "assert(json.parse('null') == nil and json.parse('0') == 0 and json.parse('\"\"') == '')",
      nullptr },
    { "escapes in JSON",
      "assert(json.parse([[\"a\\n\\t\\\"\\\\\\/\\u00e9\\u20AC\\ud83d\\ude00\"]]) == 'a\\n\\t\"\\\\/é€😀')\n"
      "assert(json.parse([[\"\\ud83d!\\ude00\\u0000\"]]) == '\\u{FFFD}!\\u{FFFD}\\0')",
      nullptr },
    { "broken JSON is an error",
      "for _, text in ipairs { '', ' ', '{', '[', '[1', '[1,', '[1,]', '{\"a\"', '{\"a\":', '{\"a\":1', '{\"a\":1,}',\n"
      "'{a:1}', '\"', '\"a', '\"\\\\', '\"\\\\x\"', '\"\\\\u12\"', '\"a\\nb\"', '01', '1.', '.5', '-', '+1', '1e', "
      "'0x10',\n"
      "'tru', 'nul', 'NaN', 'Infinity', '1 2', '[1 2]', '{\"a\" 1}', '[}', '\\0', ('['):rep(65) .. (']'):rep(65) } do\n"
      "local v, e = json.parse(text) assert(v == nil and e.code == 'invalid' and e.op == 'parse', text) end\n"
      "assert(json.parse(('['):rep(64) .. (']'):rep(64)))\n"
      "assert(select(2, json.parse('[1,\\n2,\\n x]')).message == '(line 3) a value was expected')",
      nullptr },
    { "JSON is written",
      "assert(json.write({ b = { 1, 2.5, 'x' }, a = true, c = {} }) == '{\"a\":true,\"b\":[1,2.5,\"x\"],\"c\":{}}')\n"
      "assert(json.write(nil) == 'null' and json.write(1e300) == '1e+300' and json.write(0.1) == '0.1')\n"
      "assert(json.write('a\"\\\\\\n\\1é') == [[\"a\\\"\\\\\\n\\u0001é\"]])",
      nullptr },
    { "JSON survives a round trip",
      "local t = {} for i = 1, 3000 do t['key ' .. i .. ('x'):rep(i % 60)] = { i, i / 7, tostring(i), i % 2 == 0 } "
      "end\n"
      "local text = json.write(t) local back = json.parse(text) assert(json.write(back) == text)\n"
      "for k, v in pairs(t) do for i = 1, 4 do assert(back[k][i] == v[i]) end end",
      nullptr },
    { "JSON cannot hold a function", "json.write { a = print }", "JSON has no way to write a function" },
    { "JSON cannot hold what is no number", "json.write(0/0)", "JSON has no way to write" },
    { "JSON cannot hold mixed tables", "json.write { 1, a = 2 }", "a table must be a list or have only texts" },
    { "JSON cannot hold gaps", "json.write { 1, nil, 3, nil, 5 }", "a table must be a list or have only texts" },
    { "JSON of a table that contains itself", "local t = {} t.t = t json.write(t)", "one that contains itself" },
    { "a mistake does not stop the collector",
      "for i = 1, 100 do pcall(json.write, print) end assert(collectgarbage('isrunning'))", nullptr },
    { "a capability that was granted", "test.granted()", nullptr },
    { "a capability that is missing", "test.denied()", "needs the capability 'test.denied'" },

    { "a number is no text", "test.echo(5)", "bad argument #1 to 'echo' (text must be string, got number)" },
    { "a text is no number", "test.kinds(true, '3', 1)", "#2 to 'kinds' (b must be integer, got string)" },
    { "a fraction is no integer", "test.kinds(true, 3.5, 1)", "b must be integer, got a number with a fraction" },
    { "a missing argument", "test.kinds(true)", "b must be integer, got no value" },
    { "nil is no value", "test.echo(nil)", "text must be string, got nil" },
    { "too many arguments", "test.echo('a', 'b')", "test.echo takes at most 1 arguments, got 2" },
    { "even if they are nil", "test.nothing(nil)", "takes at most 0 arguments, got 1" },

    { "buffers of every kind",
      "for kind, big in pairs { u8 = 255, i16 = -32768, i32 = 2147483647, f32 = 0.5, f64 = 1e300 } do\n"
      "local b = buffer.new(kind, 3) b:set(3, big) assert(b:get(3) == big and b:get(1) == 0 and b:count() == 3)\n"
      "b:fill(1) assert(b:get(1) == 1 and b:get(3) == 1) end\n"
      "assert(math.type(buffer.new('u8', 1):get(1)) == 'integer')",
      nullptr },
    { "a buffer gives its bytes",
      "local b = buffer.new('i16', 2) b:set(1, 258) assert(b:bytes() == '\\2\\1\\0\\0')\n"
      "assert(buffer.new('f64', 0):bytes() == '')",
      nullptr },
    { "buffers copy, also into themselves",
      "local a, b = buffer.new('u8', 2), buffer.new('u8', 4) a:set(1, 7) a:set(2, 8) b:copy(a, 3) b:copy(a)\n"
      "assert(b:bytes() == '\\7\\8\\7\\8') b:copy(b) assert(b:bytes() == '\\7\\8\\7\\8') b:copy(buffer.new('u8', 0), "
      "5)",
      nullptr },
    { "index 0", "buffer.new('u8', 3):get(0)", "Buffer:get: index 0 is outside of 1 to 3" },
    { "an index after the end", "buffer.new('u8', 3):set(4, 0)", "index 4 is outside" },
    { "the largest index", "buffer.new('u8', 3):get(math.maxinteger)", "is outside" },
    { "the smallest index", "buffer.new('u8', 3):get(math.mininteger)", "is outside" },
    { "a value that does not fit", "buffer.new('u8', 3):set(1, 256)", "256 does not fit into u8" },
    { "not a number does not fit", "buffer.new('i32', 3):fill(0/0)", "does not fit into i32" },
    { "a copy that is too long", "buffer.new('u8', 3):copy(buffer.new('u8', 3), 2)", "do not fit into 3" },
    { "a copy far outside", "buffer.new('u8', 3):copy(buffer.new('u8', 0), math.maxinteger)", "do not fit" },
    { "a copy before the start", "buffer.new('u8', 3):copy(buffer.new('u8', 1), math.mininteger)", "do not fit" },
    { "a copy of another kind", "buffer.new('u8', 3):copy(buffer.new('i16', 1))", "cannot copy i16 into u8" },
    { "an unknown kind", "buffer.new('u9', 3)", "kind must be" },
    { "a negative count", "buffer.new('u8', -1)", "must not be negative" },
    { "too much memory is an error, not a crash",
      "for _, n in ipairs { 1 << 40, math.maxinteger } do\n"
      "local b, e = buffer.new('f64', n) assert(b == nil and e.code == 'no_memory') end",
      nullptr },
    { "garbage does not use up the memory of objects", "for i = 1, 100 do assert(buffer.new('u8', 100 << 20)) end",
      nullptr },

    { "a closed object", "local b = buffer.new('u8', 1) b:close() b:close() b:get(1)",
      "calling 'get' on bad self (it is closed)" },
    { "a closed object as an argument", "local a, b = buffer.new('u8', 1), buffer.new('u8', 1) b:close() a:copy(b)",
      "#1 to 'copy' (it is closed)" },
    { "<close> closes", "local b do local c <close> = buffer.new('u8', 1) b = c end assert(tostring(b):find('closed'))",
      nullptr },
    { "something else as self", "buffer.new('u8', 1).get({}, 1)", "self must be Buffer, got table" },
    { "a text as self", "buffer.new('u8', 1).get('x', 1)", "self must be Buffer, got string" },
    { "no self at all", "buffer.new('u8', 1).get()", "self must be Buffer, got no value" },
    { "close needs an object", "buffer.new('u8', 1).close('x')", "Buffer expected, got string" },
    { "scripts cannot reach the metatable",
      "local b = buffer.new('u8', 1) assert(getmetatable(b) == 'Buffer' and not pcall(setmetatable, b, {}))", nullptr },
    { "log takes odd text", "log.info('two\\nlines \\27[31m') log.warn('') log.error('\\0')", nullptr },
};

static void check_scripts(void) {
    Running running;
    if (!start(&running)) {
        check(false, "an app starts", "it does not");
        stop(&running);
        return;
    }
    for (size_t i = 0; i < sizeof(SCRIPTS) / sizeof(SCRIPTS[0]); i++) {
        HostStatus  status   = run(&running, SCRIPTS[i].code);
        const char *expected = SCRIPTS[i].error, *error = status == HOST_OK ? "no error" : host_error(running.host);
        bool ok = expected == nullptr ? status == HOST_OK : status == HOST_ERROR && strstr(error, expected) != nullptr;
        check(ok, SCRIPTS[i].name, error);
        if (running.app.call.used != 0) {
            check(false, "temporary memory is freed", SCRIPTS[i].name);
        }
    }
    bool ok = run(&running, "collectgarbage() collectgarbage()") == HOST_OK;
    check(ok && running.app.handles.count == 0 && running.app.memory == 0, "garbage closes its objects",
          "some are left");
    ok = run(&running, "kept = {} for i = 1, 100 do kept[i] = buffer.new('u8', i) end") == HOST_OK;
    check(ok && running.app.handles.count == 100, "objects in use stay", "they do not");
    stop(&running);
    check(running.app.memory == 0 && running.app.handles.count == 0, "closing an app closes its objects",
          "some are left");
}

static size_t g_peak;

static int note_memory(lua_State *L) {
    size_t memory = host_memory(host_of(L));
    g_peak        = memory > g_peak ? memory : g_peak;
    return 0;
}

static void check_dropped_objects(void) {
    Running running;
    bool    ok = start(&running);
    if (ok) {
        lua_register(host_state(running.host), "note_memory", note_memory);
        ok = run(&running, "for i = 1, 400000 do buffer.new('u8', 10) if i % 1000 == 0 then note_memory() end end") ==
             HOST_OK;
    }
    char detail[100];
    snprintf(detail, sizeof(detail), "%zu KB at most", g_peak / 1024);
    check(ok && g_peak < 1 << 20, "memory stays low when a script drops 400,000 objects", detail);
    stop(&running);
}

// Lua runs out of memory at every possible point of a call
static void check_low_memory(void) {
    int  refused = 0, finished = 0;
    bool ok = true;
    for (size_t memory = 20 << 10; memory < 80 << 10; memory += 64) {
        Running running = {};
        Error   error   = {};
        ok              = ok && app_open(&running.app, &PACKAGE);
        running.host    = host_create(&(HostLimits){ .memory_max = memory, .soft_ms = 10'000, .hard_ms = 20'000 });
        scheduler_open(&running.scheduler, running.host, &running.app);
        if (running.host != nullptr && bind_modules(&running.scheduler, ALL, ALL_COUNT, &error)) {
            HostStatus status = run(&running, "for i = 1, 50 do local b = buffer.new('u8', 9) b:set(1, 1) b:bytes()\n"
                                              "test.fail() test.echo(('x'):rep(2000)) test.block()\n"
                                              "test.things { { name = 'a', tags = { 'b' } } } test.records(false)\n"
                                              "json.write(json.parse('[1, {\"a\": \"\\\\n\"}]')) end");
            ok                = ok && status != HOST_TIMEOUT && running.app.call.used == 0;
            refused += status != HOST_OK;
            finished += status == HOST_OK;
        } else {
            refused++;
        }
        host_destroy(running.host);
        app_close(&running.app);
        ok = ok && running.app.memory == 0;
    }
    char text[100];
    snprintf(text, sizeof(text), "little memory: %d times refused, %d times enough", refused, finished);
    check(ok && refused > 0 && finished > 0, text, "something was left behind");
}

static void check_bad_modules(void) {
    static const Function    TWICE[]    = { { "f", do_nothing, "", "", nullptr, "." },
                                            { "f", do_nothing, "", "", nullptr, "." } };
    static const Function    WRONG[]    = { { "f", do_nothing, "a: what", "", nullptr, "." } };
    static const Function    EMPTY[]    = { { "f", nullptr, "", "", nullptr, "." } };
    const Module             bad[]      = { { .name = "bad", .functions = TWICE, .function_count = 2 },
                                            { .name = "bad", .functions = WRONG, .function_count = 1 },
                                            { .name = "bad", .functions = EMPTY, .function_count = 1 } };
    static const char *const EXPECTED[] = { "bad.f is described twice", "bad.f has a wrong description",
                                            "bad.f does nothing" };
    for (size_t i = 0; i < 3; i++) {
        App       app;
        Error     error = {};
        Host     *host  = host_create(&LIMITS);
        bool      ok    = app_open(&app, &NOTHING);
        Scheduler scheduler;
        scheduler_open(&scheduler, host, &app);
        ok = ok && !bind_modules(&scheduler, (const Module *const[]){ &bad[i] }, 1, &error);
        check(ok && strcmp(error.message, EXPECTED[i]) == 0, EXPECTED[i], error.message);
        host_destroy(host);
        app_close(&app);
    }
}

static void check_app_cycles(void) {
    constexpr int COUNT  = HAS_ASAN ? 500 : 10'000;
    Growth        growth = {};
    bool          ok     = true;
    for (int i = 0; i < COUNT && ok; i++) {
        Running running;
        ok = start(&running) && run(&running, "x = buffer.new('u8', 1000) coroutine.wrap(function() y = buffer.new("
                                              "'f32', 10) coroutine.yield() end)() test.echo('x')") == HOST_OK;
        stop(&running);
        growth_note(&growth, i, COUNT);
    }
    growth_check(&growth, ok, COUNT, "apps");
}

int main(void) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    check_arena();
    check_handles();
    check_handles_at_random();
    check_errors();
    check_descriptions();
    check_scripts();
    check_dropped_objects();
    check_low_memory();
    check_bad_modules();
    check_app_cycles();
    return test_end();
}
