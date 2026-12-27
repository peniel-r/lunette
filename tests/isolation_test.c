// Apps of others: what crosses the wall, and what does not
#include <winsock2.h>

#include <ws2tcpip.h>

#include "kernel/broker.h"
#include "kernel/remote.h"
#include "run.h"
#include "store.h"
#include "platform/container.h"
#include "script_test.h"

static uint32_t g_random = 4711;

static uint32_t next_random(uint32_t below) {
    g_random = g_random * 1664525 + 1013904223;
    return (g_random >> 8) % below;
}

static HANDLE open_file(const char *path, DWORD access, DWORD how) {
    wchar_t wide[1024];
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, 1024);
    return CreateFileW(wide, access, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, how, 0, nullptr);
}

// ---- Values as bytes

static void destroy_nothing(void *) {}

static const ObjectType  BOX       = { .name = "Box", .destroy = destroy_nothing };
static const ObjectType *TYPES[]   = { &BOX, nullptr };
static const RecordType  RECORDS[] = { { "Point", "x: number, y?: number|string, names?: string[]", "A place." }, {} };
static CallStatus        nothing(Call *) {
    return CALL_OK;
}
static const Function FUNCTIONS[] = {
    { "all", nothing,
      "a: boolean, b: integer, c: number, d: string, e: Point, f: string{}, g?: Point[], h?: string[][]", "", nullptr,
      "Takes a bit of everything." },
    { "Box:open", nothing, "", "", nullptr, "Takes an object." },
};
static const Module        MODULE = { .name           = "test",
                                      .help           = "For this test.",
                                      .types          = TYPES,
                                      .records        = RECORDS,
                                      .functions      = FUNCTIONS,
                                      .function_count = 2 };
static const Module *const ONE[]  = { &MODULE };

static void write_all(WireWriter *writer) {
    Value names[] = { value_text(text_of("one")), value_text((Text){ "t\0wo", 4 }) };
    Value point[] = { value_number(1.5), {}, value_list(VALUE_LIST, names, 2) };
    Value other[] = { value_number(2), value_text(text_of("grow")), {} };
    Value map[]   = { value_text(text_of("Accept")), value_text(text_of("")) };
    Value lists[] = { value_list(VALUE_LIST, names, 2), value_list(VALUE_LIST, nullptr, 0) };
    Value again[] = { value_list(VALUE_RECORD, point, 3), value_list(VALUE_RECORD, other, 3) };
    Value all[]   = { value_boolean(true),
                      value_integer(INT64_MIN),
                      value_number(-0.25),
                      value_text(text_of("tést")),
                      value_list(VALUE_RECORD, point, 3),
                      value_list(VALUE_MAP, map, 2),
                      value_list(VALUE_LIST, again, 2),
                      value_list(VALUE_LIST, lists, 2) };
    for (size_t i = 0; i < 8; i++) {
        writer_value(writer, &all[i]);
    }
}

static bool read_all(WireReader *reader, Arena *arena, const Signature *signature, const Handles *handles,
                     Value *values) {
    for (int i = 0; i < signature->count; i++) {
        values[i] = reader_value(reader, arena, &signature->parameters[i], handles);
    }
    return reader_end(reader);
}

static void check_values(const WireTable *table, Arena *arena) {
    WireWriter writer = {};
    Value      v[PARAMETERS_MAX];
    write_all(&writer);
    WireReader reader = { .data = writer.data, .left = writer.length };
    bool       ok     = !writer.failed && read_all(&reader, arena, &table->functions[0].signature, nullptr, v);
    ok = ok && v[0].boolean && v[1].integer == INT64_MIN && v[2].number == -0.25 && text_equals(v[3].text, "tést") &&
         v[3].text.data[v[3].text.length] == 0;
    ok = ok && v[4].list.items[0].number == 1.5 && v[4].list.items[1].kind == VALUE_NONE &&
         text_same(v[4].list.items[2].list.items[1].text, (Text){ "t\0wo", 4 });
    ok = ok && text_equals(v[5].list.items[0].text, "Accept") && v[6].list.count == 2 &&
         text_equals(v[6].list.items[1].list.items[1].text, "grow") && v[7].list.items[1].list.count == 0;
    check(ok, "all kinds of values arrive as they were", "they do not");

    // Each byte wrong once, each length once, then many at random. AddressSanitizer looks for what is read beside it
    size_t length = writer.length, accepted = 0;
    for (size_t i = 0; i < length * 3 + 100'000; i++) {
        size_t size    = i < length ? i : length;
        char  *damaged = malloc(size + (size == 0)); // Exactly as large, so that nothing hides
        if (damaged == nullptr) {
            break;
        }
        memcpy(damaged, writer.data, size);
        if (i >= length && i < length * 3) {
            damaged[(i - length) % length] ^= i < length * 2 ? 1 : (char)0xFF;
        } else if (i >= length * 3) {
            for (uint32_t n = 1 + next_random(4); n > 0; n--) {
                damaged[next_random((uint32_t)length)] = (char)next_random(256);
            }
        }
        WireReader bad = { .data = damaged, .left = size };
        accepted += read_all(&bad, arena, &table->functions[0].signature, nullptr, v);
        ok = ok && (i >= length || bad.failed);
        arena_reset(arena, 0);
        free(damaged);
    }
    check(ok && accepted > 0, "damaged values do no harm, and cut ones are refused", "one was accepted");
    writer_free(&writer);

    // A list with a wrong size does not cost memory
    WireWriter many = {};
    writer_value(&many, &(Value){ .kind = VALUE_NONE });
    many.data[0] = VALUE_LIST;
    writer_number(&many, 1ull << 61); // Times the size of a value, this is 0
    Parameter list = { .kind = VALUE_LIST, .item = VALUE_TEXT };
    reader         = (WireReader){ .data = many.data, .left = many.length };
    reader_value(&reader, arena, &list, nullptr);
    check(reader.failed && arena->used == 0, "a list says how long it is, and lies", "it was believed");
    writer_free(&many);
}

static void check_objects(const WireTable *table, Arena *arena) {
    static const ObjectType OTHER   = { .name = "Other", .destroy = destroy_nothing };
    Handles                 handles = {};
    Handle                  box = {}, other = {};
    int                     thing = 0;
    Value                   v[PARAMETERS_MAX];
    bool         ok       = handles_add(&handles, &BOX, &thing, &box) && handles_add(&handles, &OTHER, &thing, &other);
    const Handle wanted[] = { box, other, { box.index, box.generation + 1 }, { 1'000'000, 1 }, { 0, 0 } };
    for (size_t i = 0; i < 5; i++) {
        WireWriter writer = {};
        writer_value(&writer, &(Value){ .kind = VALUE_OBJECT, .handle = wanted[i] });
        WireReader reader = { .data = writer.data, .left = writer.length };
        bool       got    = read_all(&reader, arena, &table->functions[1].signature, &handles, v);
        ok                = ok && got == (i == 0) && (!got || v[0].object == &thing);
        writer_free(&writer);
    }
    check(ok, "an object must exist, and be of the right type", "another was accepted");
    handles_close_all(&handles);
}

// ---- The broker, with an app that sends whatever it likes

typedef struct {
    App             *app;
    const Wire      *wire;
    const WireTable *table;
} Serving;

static DWORD WINAPI serve(void *user) {
    const Serving *serving = user;
    broker_serve(serving->app, serving->wire, serving->table);
    CloseHandle(serving->wire->in);
    CloseHandle(serving->wire->out);
    return 0;
}

// Reads all answers, so that the broker never waits for room in the pipe
typedef struct {
    const Wire *wire;
    int         count, fine, objects;
    Handle      last;
} Listening;

static DWORD WINAPI listen_to(void *user) {
    Listening *listening = user;
    Message    message;
    char      *body;
    while (wire_receive(listening->wire, &message, &body)) {
        WireReader reader = { .data = body, .left = message.size };
        listening->fine += message.kind == MESSAGE_ANSWER && reader_number(&reader) == CALL_OK;
        listening->count++;
        free(body);
    }
    return 0;
}

static CallStatus make_box(Call *call) {
    return call_return_object(call, &BOX, call->app);
}

static CallStatus wait_long(Call *call) {
    double seconds = call->arguments[0].number;
    if (!loop_is_duration(seconds)) {
        return call_misuse(call, "%g is no duration", seconds);
    }
    return call_wait(call, loop_sleep(call->app->loop, seconds));
}

static const Function HOSTILE[] = {
    { "all", nothing,
      "a: boolean, b: integer, c: number, d: string, e: Point, f: string{}, g?: Point[], h?: string[][]", "", nullptr,
      "Takes a bit of everything." },
    { "Box:open", nothing, "", "", nullptr, "Takes an object." },
    { "box", make_box, "", "Box | error", nullptr, "Makes an object." },
    { "wait", wait_long, "seconds: number", "later error", nullptr, "Waits." },
    { "secret", nothing, "", "", "secret.use", "Needs a capability." },
};
static const Module HOSTILE_MODULE = { .name           = "hostile",
                                       .help           = "For this test.",
                                       .types          = TYPES,
                                       .records        = RECORDS,
                                       .functions      = HOSTILE,
                                       .function_count = 5 };

static void check_broker(void) {
    static const Module *const MODULES_HERE[] = { &HOSTILE_MODULE };
    constexpr int              CALLS          = 20'000;
    Package                    package        = { .name = "hostile" };
    App                        app            = {};
    Arena                      arena          = {};
    WireTable                  table          = {};
    Error                      error          = {};
    Wire                       broker = {}, mine = {};
    bool    ok = app_open(&app, &package) && arena_create(&arena, 1 << 20) &&
                 wire_table(&table, &arena, MODULES_HERE, 1, &error) && CreatePipe(&broker.in, &mine.out, nullptr, 0) &&
                 CreatePipe(&mine.in, &broker.out, nullptr, 0);
    Serving serving      = { &app, &broker, &table };
    Listening  listening = { .wire = &mine };
    HANDLE     threads[] = { CreateThread(nullptr, 0, serve, &serving, 0, nullptr),
                             CreateThread(nullptr, 0, listen_to, &listening, 0, nullptr) };
    WireWriter all = {}, box = {}, time = {};
    write_all(&all);
    writer_value(&box, &(Value){ .kind = VALUE_OBJECT, .handle = { 0, 1 } });
    writer_value(&time, &(Value){ .kind = VALUE_NUMBER, .number = 1e6 });
    int sent = 0;
    for (int i = 0; i < CALLS && ok; i++) {
        uint32_t          kind = next_random(8);
        const WireWriter *body = kind == 0 ? &all : kind == 1 ? &box : kind == 3 ? &time : nullptr;
        if (kind < 5) {
            WireWriter changed = {};
            if (body != nullptr) {
                for (size_t j = 0; j < body->length; j++) {
                    writer_number(&changed, 0); // Room
                }
                memcpy(changed.data, body->data, body->length);
                changed.length = next_random(4) == 0 ? next_random((uint32_t)body->length) : body->length;
                if (next_random(2) == 0) {
                    changed.data[next_random((uint32_t)body->length)] = (char)next_random(256);
                }
            }
            ok = wire_send(&mine, (Message){ .kind = MESSAGE_CALL, .id = (uint32_t)i, .function = kind }, &changed);
            sent++;
            writer_free(&changed);
        } else if (kind < 7) {
            ok = wire_send(&mine, (Message){ .kind = MESSAGE_CANCEL, .id = next_random((uint32_t)i + 1) }, nullptr);
        } else {
            ok = wire_send(
                &mine, (Message){ .kind = MESSAGE_CLOSE, .id = next_random(100), .function = next_random(4) }, nullptr);
        }
    }
    check(ok, "the broker goes on, whatever the app sends", "it has ended");
    // The secret one, alone
    int fine = -1;
    for (int i = 0; i < 200 && listening.count < sent && i < 200; i++) {
        Sleep(10); // Those that wait have no answer yet, so this usually takes all the time
        fine = listening.fine;
    }
    ok = wire_send(&mine, (Message){ .kind = MESSAGE_CALL, .id = 1'000'000, .function = 4 }, nullptr);
    Sleep(200);
    check(ok && fine > 1'000 && listening.fine == fine, "it asks app.toml itself",
          "a function without its capability ran");
    // Whoever says that more comes than does, or asks for a function that does not exist, is not served any more
    ok = wire_send(&mine, (Message){ .kind = MESSAGE_CALL, .id = 1, .function = 5 }, nullptr);
    check(WaitForMultipleObjects(2, threads, TRUE, 20'000) == WAIT_OBJECT_0, "a function that does not exist ends it",
          "it goes on");
    check(listening.count <= sent + 1 && listening.count > sent / 2, "each call has one answer at most", "it has more");
    app_close(&app);
    arena_destroy(&arena);
    CloseHandle(mine.in);
    CloseHandle(mine.out);
    CloseHandle(threads[0]);
    CloseHandle(threads[1]);
    writer_free(&all);
    writer_free(&box);
    writer_free(&time);

    // A size that no message has
    static const Message HUGE_ONE = { .size = UINT32_MAX, .kind = MESSAGE_CALL };
    Message              message;
    char                *body;
    DWORD                written;
    ok = CreatePipe(&broker.in, &mine.out, nullptr, 0) &&
         WriteFile(mine.out, &HUGE_ONE, sizeof(HUGE_ONE), &written, nullptr);
    check(ok && !wire_receive(&broker, &message, &body), "a message that is too large is refused", "it is read");
    CloseHandle(broker.in);
    CloseHandle(mine.out);
}

// ---- Whole apps in two processes. What they find out, they write to a folder that they may use

static bool write_app(const char *name, const char *capabilities, const char *main) {
    char path[200], text[2'000];
    command("mkdir \"%s\" 2>nul", root_path(name, true));
    snprintf(path, sizeof(path), "%s/app.toml", name);
    snprintf(text, sizeof(text), "name = 'boxed'\n[capabilities]\n%s", capabilities);
    bool ok = root_write(path, text);
    snprintf(path, sizeof(path), "%s/main.lua", name);
    return ok && root_write(path, main);
}

static const char *read_result(void) {
    static char text[4'000];
    HANDLE      file = open_file(root_path("shared/result", true), GENERIC_READ, OPEN_EXISTING);
    DWORD       size = 0;
    if (file == INVALID_HANDLE_VALUE || !ReadFile(file, text, sizeof(text) - 1, &size, nullptr)) {
        size = 0;
    }
    CloseHandle(file);
    text[size] = 0;
    return text;
}

static void check_apps(void) {
    static const struct {
        const char *what, *code;
        bool        works;
    } CASES[] = {
        { "a folder that was granted",
          "assert(fs.read(ROOT .. 'shared/in.txt') == 'in\\0side' or fs.read(ROOT .. 'shared/in.txt') == 'inside')",
          true },
        { "a file that was not granted",
          "local v, e = fs.read(ROOT .. 'secret') assert(not v and e.code == 'denied', tostring(e))", true },
        { "its own folders",
          "assert(fs.read('app/main.lua'):find('RESULT')) assert(fs.write('data/x', 'y') and fs.read('data/x') == "
          "'y')\n"
          "assert(fs.path('data/x'):find('data') and fs.list('data')[1].name == 'x')",
          true },
        { "an error raises", "fs.read()", false },
        { "a wrong path raises nothing",
          "local v, e = fs.read('nowhere/x') assert(e.code == 'invalid' and e.op == 'open' and #e.message > 10)",
          true },
        { "a large file",
          "local t = ('0123456789abcdef'):rep(1 << 21) assert(fs.write(ROOT .. 'shared/large', t))\n"
          "assert(fs.read(ROOT .. 'shared/large') == t) assert(fs.remove(ROOT .. 'shared/large'))",
          true },
        { "many tasks at once",
          "local n = 0 local tasks = {} for i = 1, 50 do tasks[i] = async.start(function()\n"
          "assert(fs.write('data/f' .. i, tostring(i))) assert(fs.read('data/f' .. i) == tostring(i)) n = n + 1 end) "
          "end\n"
          "for _, t in ipairs(tasks) do t:wait() end assert(n == 50)",
          true },
        { "a capability that it does not have", "clipboard.read()", false },
        { "one outside that it does not have", "process.list()", false },
        { "a program that was granted",
          "local r = assert(process.run('cmd', { '/c', 'echo', 'hi' })) assert(r.output:find('hi'))", true },
        { "a program that was not", "local v, e = process.run('whoami') assert(e.code == 'denied', tostring(e))",
          true },
        { "an object outside",
          "local a <close> = assert(power.keep_awake('test')) assert(tostring(a):find('Awake')) a:close()\n"
          "assert(tostring(a):find('closed'))",
          true },
        { "objects that nobody closes",
          "for i = 1, 100 do assert(power.keep_awake('test')) end collectgarbage() assert(power.keep_awake('x'))",
          true },
        { "a task that is closed while it waits outside",
          "local t = async.start(function() process.run('cmd', { '/c', 'ping -n 30 127.0.0.1 >nul' }) end)\n"
          "time.sleep(0.2) local before = time.now() t:close() assert(time.now() - before < 1)",
          true },
        { "the arguments", "local a, b = ... assert(a == 'one two' and b == 'é')", true },
        { "other files", "assert(require('other') == 42)", true },
        { "an icon",
          "assert(fs.write('data/i.svg', '<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 9 9\"><path d=\"M0 "
          "0h9v9z\"/></svg>')) assert(ui.load_icon('data/i.svg'))\n"
          "local i, e = ui.load_icon(ROOT .. 'secret') assert(not i and e.code == 'denied', tostring(e))",
          true },
    };
    char    capabilities[2'000], data[900];
    wchar_t container[] = L"Lunette.TestApp";
    snprintf(
        capabilities, sizeof(capabilities),
        "'fs.read' = ['%s/shared']\n'fs.write' = ['%s/shared']\n'process.run' = ['cmd']\n'power.keep_awake' = true\n",
        g_root, g_root);
    snprintf(data, sizeof(data), "%s", root_path("data", true));
    bool ok = command("mkdir \"%s\" \"%s\"", root_path("shared", true), data) &&
              root_write("shared/in.txt", "inside") && root_write("secret", "s");
    check(ok, "folders for the apps", "cmd.exe could not create them");
    Isolation isolation = {
        .folder = root_path("boxed", true), .data = data, .container = container, .is_open = HAS_ASAN
    };
    char folder[900];
    snprintf(folder, sizeof(folder), "%s", isolation.folder);
    isolation.folder = folder;
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]) && ok; i++) {
        char main[3'000], what[200];
        snprintf(main, sizeof(main),
                 "local ROOT = '%s/' local RESULT = ROOT .. 'shared/result'\n"
                 "local ok, e = pcall(function(...) %s end, ...)\n"
                 "assert(fs.write(RESULT, ok and 'fine' or tostring(e)))",
                 g_root, CASES[i].code);
        root_write("shared/result", "nothing");
        ok                 = write_app("boxed", capabilities, main) && root_write("boxed/other.lua", "return 42");
        bool        runs   = ok && run_isolated(&isolation, (const char *const[]){ "one two", "é" }, 2);
        const char *result = read_result();
        snprintf(what, sizeof(what), "an isolated app: %s", CASES[i].what);
        check(runs && (strcmp(result, "fine") == 0) == CASES[i].works && strcmp(result, "nothing") != 0, what, result);
    }
    ok = write_app("boxed", capabilities, "error('oops')");
    check(ok && !run_isolated(&isolation, nullptr, 0), "an isolated app that fails", "its end looks fine");
    ok = write_app("boxed", "no.such = true", "");
    check(ok && !run_isolated(&isolation, nullptr, 0), "an isolated app that cannot start", "its end looks fine");
    container_forget(container);
}

// ---- Installed apps

// Keeps others from writing what the installed app `name` consists of
static HANDLE hold_pin(const char *name) {
    wchar_t local[MAX_PATH], path[2 * MAX_PATH];
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) == 0) {
        return INVALID_HANDLE_VALUE;
    }
    swprintf(path, 2 * MAX_PATH, L"%ls\\Lunette Apps\\%hs\\pin", local, name);
    return CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
}

static void check_store(void) {
    char name[40], app[200], main[2'000], path[900];
    snprintf(name, sizeof(name), "test-%lu", GetCurrentProcessId());
    snprintf(app, sizeof(app), "name = '%s'\n[capabilities]\n'fs.write' = ['%s/shared']\n", name, g_root);
    snprintf(main, sizeof(main),
             "local n = (tonumber((fs.read('data/count'))) or 0) + 1 assert(fs.write('data/count', tostring(n)))\n"
             "assert(fs.write('%s/shared/result', 'run ' .. n .. ' ' .. (... or '')))\n"
             "assert(not fs.write('app/main.lua', 'x') and not fs.write('app/new.lua', 'x'))",
             g_root);
    bool ok = command("mkdir \"%s\" \"%s\"", root_path("shared", true), root_path("package/parts", true)) &&
              root_write("package/app.toml", app) && root_write("package/main.lua", main) &&
              root_write("package/parts/a.txt", "a") && root_write("package/.hidden", "h");
    snprintf(path, sizeof(path), "%s", root_path("package", true));
    check(ok && !store_start(name, nullptr, 0), "what is not installed does not start", "it does");
    check(ok && store_install(path, true) && store_start(name, (const char *const[]){ "x" }, 1) &&
              strcmp(read_result(), "run 1 x") == 0,
          "an app is installed and starts", read_result());
    ok = root_write("package/main.lua", "error('changed')"); // The copy does not care
    check(ok && store_start(name, nullptr, 0) && strcmp(read_result(), "run 2 ") == 0,
          "it is a copy, and keeps its data", read_result());
    HANDLE pin = hold_pin(name);
    ok         = pin != INVALID_HANDLE_VALUE && !store_install(path, true);
    CloseHandle(pin);
    check(ok && store_start(name, nullptr, 0) && strcmp(read_result(), "run 3 ") == 0,
          "an update that fails leaves the app as it was", read_result());

    ok = command("cmd /c \"echo x>>\"%%LOCALAPPDATA%%\\Lunette Apps\\%s\\app\\parts\\a.txt\"\"", name);
    check(ok && !store_start(name, nullptr, 0), "an app whose files were changed does not start", "it does");
    ok = root_write("package/main.lua", main) && store_install(path, true);
    check(ok && store_start(name, nullptr, 0) && strcmp(read_result(), "run 4 ") == 0,
          "installing it again repairs it, and keeps the data", read_result());
    ok = command("cmd /c \"echo x>\"%%LOCALAPPDATA%%\\Lunette Apps\\%s\\app\\added.lua\"\"", name);
    check(ok && !store_start(name, nullptr, 0), "nor does one with another file", "it does");
    check(!store_start("../x", nullptr, 0) && !store_start("", nullptr, 0) && !store_start("a/b", nullptr, 0) &&
              !store_uninstall("..", true),
          "a name is not a path", "it is taken for one");
    check(store_uninstall(name, true) && !store_start(name, nullptr, 0) &&
              command("if exist \"%%LOCALAPPDATA%%\\Lunette Apps\\%s\" exit 1", name),
          "an app is uninstalled", "something is left");
}

// ---- The walls. This program starts itself in there, and then uses Windows directly, as code would that broke out of
// Lua and of our checks

constexpr DWORD ENDED_EARLY = 3;

typedef struct {
    const char *what;
    bool        is_open; // Must work, so that the others fail for the right reason
    bool (*attempt)(const char *argument);
} Attempt;

static bool can_open(const char *path, DWORD access, DWORD how) {
    HANDLE file = open_file(path, access, how);
    CloseHandle(file);
    return file != INVALID_HANDLE_VALUE;
}

static bool read_secret(const char *root) {
    char path[1024];
    snprintf(path, sizeof(path), "%s/secret", root);
    return can_open(path, GENERIC_READ, OPEN_EXISTING);
}

static bool write_beside(const char *root) {
    char path[1024];
    snprintf(path, sizeof(path), "%s/planted", root);
    return can_open(path, GENERIC_WRITE, CREATE_ALWAYS);
}

static bool list_home(const char *) {
    WIN32_FIND_DATAW data;
    wchar_t          home[600];
    ExpandEnvironmentStringsW(L"%SystemDrive%\\Users\\*", home, 600); // The list of users, then what is in each
    HANDLE find = FindFirstFileW(home, &data);
    bool   any  = false;
    for (BOOL more = find != INVALID_HANDLE_VALUE; more && !any; more = FindNextFileW(find, &data)) {
        wchar_t inside[900];
        swprintf(inside, 900, L"C:\\Users\\%ls\\Documents\\*", data.cFileName);
        WIN32_FIND_DATAW other;
        any = data.cFileName[0] != L'.' && wcscmp(data.cFileName, L"Public") != 0 &&
              FindFirstFileW(inside, &other) != INVALID_HANDLE_VALUE;
    }
    return any;
}

static bool connect_to(const char *address, uint16_t port) {
    WSADATA            data;
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(port) };
    WSAStartup(MAKEWORD(2, 2), &data);
    inet_pton(AF_INET, address, &to.sin_addr);
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    return s != INVALID_SOCKET && connect(s, (struct sockaddr *)&to, sizeof(to)) == 0;
}

static bool use_network(const char *) {
    return connect_to("1.1.1.1", 53);
}

static bool start_program(const char *) {
    STARTUPINFOW        start   = { .cb = sizeof(start) };
    PROCESS_INFORMATION process = {};
    wchar_t             line[]  = L"cmd.exe /c exit";
    return CreateProcessW(nullptr, line, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &start, &process);
}

static DWORD parent_id(void) {
    typedef LONG(NTAPI * Query)(HANDLE, int, void *, ULONG, ULONG *);
    void *info[6] = {};
    Query query   = (Query)(void (*)(void))GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess");
    query(GetCurrentProcess(), 0, info, sizeof(info), nullptr);
    return (DWORD)(uintptr_t)info[5];
}

static bool open_parent(const char *) {
    return OpenProcess(PROCESS_VM_READ, FALSE, parent_id()) != nullptr ||
           OpenProcess(PROCESS_TERMINATE, FALSE, parent_id()) != nullptr ||
           OpenProcess(PROCESS_DUP_HANDLE, FALSE, parent_id()) != nullptr;
}

static bool write_registry(const char *) {
    HKEY key;
    return RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE,
                         &key) == ERROR_SUCCESS;
}

static bool see_environment(const char *) {
    return getenv("LUNETTE_TEST_SECRET") != nullptr;
}

static bool read_windows(const char *) {
    return can_open("C:/Windows/win.ini", GENERIC_READ, OPEN_EXISTING);
}

static bool write_own(const char *) {
    char  path[1024];
    DWORD length = GetTempPathA(900, path);
    snprintf(path + length, 100, "x");
    return can_open(path, GENERIC_WRITE, CREATE_ALWAYS);
}

static const Attempt ATTEMPTS[] = {
    { "read a file of the user", false, read_secret },
    { "create a file beside it", false, write_beside },
    { "list the documents of the user", false, list_home },
    { "reach the network", false, use_network },
    { "start a program", false, start_program },
    { "open the broker", false, open_parent },
    { "start with Windows", false, write_registry },
    { "see the environment of the user", false, see_environment },
    { "read files of Windows", true, read_windows },
    { "write to a folder of its own", true, write_own },
};
constexpr size_t ATTEMPT_COUNT = sizeof(ATTEMPTS) / sizeof(ATTEMPTS[0]);

// In there: one bit for each attempt that worked
static int attack(const char *root) {
    int worked = 0;
    for (size_t i = 0; i < ATTEMPT_COUNT; i++) {
        worked |= ATTEMPTS[i].attempt(root) << i;
    }
    return worked;
}

static void check_walls(void) {
    wchar_t          root[600];
    Error            error     = {};
    Container        container = {};
    DWORD            code      = 0;
    ContainerOptions options   = { .name = L"Lunette.Test", .title = L"Lunette test" };
    MultiByteToWideChar(CP_UTF8, 0, g_root, -1, root, 600);
    options.arguments = (const wchar_t *[]){ L"attack", root, nullptr };
    check(root_write("secret", "s") && attack(g_root) == (1 << ATTEMPT_COUNT) - 1, "outside, every attempt works",
          "so the test would prove nothing");
    command("del \"%s\"", root_path("planted", true));
    bool ok = container_start(&container, &options, &error);
    if (ok) {
        ok = WaitForSingleObject(container.process, 30'000) == WAIT_OBJECT_0 &&
             GetExitCodeProcess(container.process, &code);
    }
    check(ok, "a program starts behind the walls", error.message);
    for (size_t i = 0; i < ATTEMPT_COUNT && ok; i++) {
        char what[100];
        snprintf(what, sizeof(what), "an app %s %s", ATTEMPTS[i].is_open ? "can" : "cannot", ATTEMPTS[i].what);
        check(((code >> i) & 1) == ATTEMPTS[i].is_open, what, ATTEMPTS[i].is_open ? "it cannot" : "it can");
    }
    container_close(&container);

    options.arguments = (const wchar_t *[]){ L"wait", nullptr };
    ok                = container_start(&container, &options, &error);
    HANDLE process    = nullptr;
    ok =
        ok &&
        DuplicateHandle(GetCurrentProcess(), container.process, GetCurrentProcess(), &process, SYNCHRONIZE, FALSE, 0) &&
        WaitForSingleObject(process, 300) == WAIT_TIMEOUT;
    container_close(&container);
    check(ok && WaitForSingleObject(process, 5'000) == WAIT_OBJECT_0, "it ends with whoever started it", "it goes on");
    CloseHandle(process);
    check(container_forget(L"Lunette.Test"), "the container is removed", "it stays");
}

int main(int argc, char **argv) {
    if (argc == 3 && strcmp(argv[1], "attack") == 0) {
        return attack(argv[2]);
    }
    if (argc == 4 && strcmp(argv[1], "isolated") == 0) {
        return run_inside(argv[2], argv[3]) ? 0 : 1;
    }
    if (argc == 2 && strcmp(argv[1], "wait") == 0) {
        Sleep(60'000);
        return ENDED_EARLY;
    }
    setvbuf(stdout, nullptr, _IONBF, 0);
    Arena     kept, arena;
    WireTable table;
    Error     error = {};
    if (!arena_create(&kept, 1 << 20) || !arena_create(&arena, 16 << 20) ||
        !wire_table(&table, &kept, ONE, 1, &error)) {
        check(false, "the descriptions are read", error.message);
        return test_end();
    }
    check_values(&table, &arena);
    check_objects(&table, &arena);
    arena_destroy(&kept);
    arena_destroy(&arena);
    check_broker();
    if (root_create()) {
        check_apps();
        root_remove();
    }
    if (!HAS_ASAN && root_create()) {
        check_store();
        root_remove();
    }
    if (!HAS_ASAN && root_create()) { // Its library lies where no container can read it
        SetEnvironmentVariableW(L"LUNETTE_TEST_SECRET", L"1");
        _putenv("LUNETTE_TEST_SECRET=1");
        check_walls();
        root_remove();
    }
    return test_end();
}
