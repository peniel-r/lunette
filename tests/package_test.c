// Apps on the disk: app.toml, their files, `require`, and the commands that run and check them
#include "bind/bind.h"
#include "kernel/package.h"
#include "modules/modules.h"
#include "platform/file.h"
#include "run.h"
#include "test.h"

#include <io.h>
#include <stdlib.h>
#include <string.h>

static CallStatus do_nothing(Call *) {
    return CALL_OK;
}

static const Function FUNCTIONS[] = {
    { "play", do_nothing, "", "", "audio.play", "." },     { "stop", do_nothing, "", "", "audio.play", "." },
    { "record", do_nothing, "", "", "audio.record", "." }, { "find", do_nothing, "", "", "audio.find", "." },
    { "free", do_nothing, "", "", nullptr, "." },
};
static bool check_place(Text value, Error *error) {
    return text_starts_with(value, "place") || error_set(error, "invalid", "check", "'%s' is no place", value.data);
}
static const Scope  SCOPES[]    = { { "audio.find", check_place, "places" }, {} };
static const Module TEST_MODULE = {
    .name           = "test",
    .scopes         = SCOPES,
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
static const Module *const ALL[] = { &TEST_MODULE, &ASYNC_MODULE, &TIME_MODULE };

// ---- app.toml

static bool read_manifest(Arena *arena, Package *package, const char *text, size_t length, Error *error) {
    return package_read_manifest(package, arena, (Text){ text, length }, ALL, 3, error);
}

static void check_manifests(void) {
    static const struct {
        const char *text, *expected; // The error, or the name and the capabilities
    } CASES[] = {
        { "name = 'a'", "a" },
        { "name = 'my-app_2'\n[capabilities]", "my-app_2" },
        { "name = 'a'\n[capabilities]\naudio.play = true\naudio.record = true", "a audio.play audio.record" },
        { "name = 'a'\n[capabilities]\naudio.play = false\n'audio.record' = true", "a audio.record" },
        { "name = 'a'\n[capabilities.audio]\nplay = true", "a audio.play" },
        { "name = 'a'\n[capabilities]\naudio.play = true\n'audio.play' = true", "(line 4) audio.play is there twice" },
        { "name = 'a'\n[capabilities]\naudio.find = true", "a audio.find" },
        { "name = 'a'\n[capabilities]\naudio.find = false", "a" },
        { "name = 'a'\n[capabilities]\naudio.find = ['place 1', 'place é']", "a audio.find(place 1,place é)" },
        { "name = 'a'\n[capabilities]\naudio.find = []", "a audio.find()" },
        { "name = 'a'\n[capabilities]\naudio.find = ['place 1',\n'plcae']", "audio.find: 'plcae' is no place" },
        { "name = 'a'\n[capabilities]\naudio.find = ['']", "(line 3) audio.find must have a list of texts" },
        { "name = 'a'\n[capabilities]\naudio.find = [1]", "audio.find must have a list of texts" },
        { "name = 'a'\n[capabilities]\naudio.find = [\"place\\u0000\"]", "audio.find must have a list of texts" },
        { "name = 'a'\n[capabilities]\naudio.find = 'place'", "audio.find must be a list, true or false" },
        { "", "it needs a name" },
        { "[capabilities]", "it needs a name" },
        { "name = 3", "(line 1) name must be" },
        { "\nname = ''", "(line 2) name must be" },
        { "name = 'A'", "name must be" },
        { "name = 'a b'", "name must be" },
        { "name = '../a'", "name must be" },
        { "name = \"a\\u0000b\"", "name must be" },
        { "name = 'a23456789012345678901234567890123'", "name must be" },
        { "name = 'a'\nname = 'b'", "(line 2) " },
        { "name = 'a'\ncapabilites = {}", "(line 2) there is no setting 'capabilites'" },
        { "name = 'a'\ncapabilities = ['audio.play']", "(line 2) capabilities must be a table" },
        { "name = 'a'\n[capabilities]\naudio.paly = true", "(line 3) there is no capability 'audio.paly'" },
        { "name = 'a'\n[capabilities]\naudio = true", "there is no capability 'audio'" },
        { "name = 'a'\n[capabilities]\naudio.play.loud = true", "there is no capability 'audio.play.loud'" },
        { "name = 'a'\n[capabilities]\n\"audio.play\\u0000\" = true", "there is no capability" },
        { "name = 'a'\n[capabilities]\naudio.play = 1", "(line 3) audio.play must be true or false" },
        { "name = 'a'\n[capabilities]\naudio.play = [true]", "audio.play must be true or false" },
        { "name = 'a'\n[capabilities]\naaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
          ".aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa = true",
          "no capability has such a long name" },
        { "name = 'a\xFF'", "UTF8" },
        { "name = 'a", "(line 1) " },
        { "= = =", "(line 1) " },
    };
    Arena arena;
    bool  created = arena_create(&arena, 4 << 20);
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]) && created; i++) {
        Package package;
        Error   error     = {};
        char    text[300] = "";
        bool    ok        = read_manifest(&arena, &package, CASES[i].text, strlen(CASES[i].text), &error);
        snprintf(text, sizeof(text), "%s", ok ? package.name : error.message);
        for (size_t j = 0; j < package.grant_count && ok; j++) {
            const Grant *grant = &package.grants[j];
            strcat(strcat(text, " "), grant->capability);
            for (size_t k = 0; k < grant->count; k++) {
                strcat(strcat(text, k == 0 ? "(" : ","), grant->values[k].data);
            }
            strcat(text, grant->is_all ? "" : grant->count == 0 ? "()" : ")");
        }
        bool same = ok ? strcmp(text, CASES[i].expected) == 0
                       : error.code != nullptr && strstr(text, CASES[i].expected) != nullptr;
        char what[100];
        snprintf(what, sizeof(what), "app.toml %zu: %s", i + 1, CASES[i].expected);
        check(same, what, text);
        arena_reset(&arena, 0);
    }
    arena_destroy(&arena);
}

static uint32_t g_random = 12345;

static uint32_t next_random(uint32_t below) {
    g_random = g_random * 1664525 + 1013904223;
    return (g_random >> 8) % below;
}

static void check_damaged_manifests(void) {
    static const char GOOD[] = "# An app\nname = \"mixer\"\n[capabilities]\naudio.play = true\n'audio.record' = false\n"
                               "audio.find = ['place', 'place 2']\n"
                               "[capabilities.test]\nx = { a = [1, 2.5, \"\\u00e9\"], b = 1979-05-27T07:32:00Z }\n";
    static const char PARTS[] = "[]{}=.,\"'\\\n#u0a-:";
    constexpr int     COUNT   = 50'000;
    Arena             arena;
    bool              ok       = arena_create(&arena, 4 << 20);
    int               accepted = 0;
    for (int i = 0; i < COUNT && ok; i++) {
        size_t length = sizeof(GOOD) - 1 - next_random(3) / 2 * next_random(sizeof(GOOD) - 1);
        char  *text   = malloc(length); // Of its exact size, so that AddressSanitizer sees every step too far
        ok            = text != nullptr;
        if (ok) {
            memcpy(text, GOOD, length);
            for (uint32_t change = next_random(5); change > 0; change--) {
                text[next_random((uint32_t)length)] =
                    next_random(2) == 0 ? (char)next_random(256) : PARTS[next_random(sizeof(PARTS) - 1)];
            }
            Package package;
            Error   error = {};
            bool    good  = read_manifest(&arena, &package, text, length, &error);
            accepted += good;
            ok = good ? package.name != nullptr && package.grant_count <= 3
                      : error.code != nullptr && error.message[0] != 0;
        }
        free(text);
        arena_reset(&arena, 0);
    }
    check(ok, "50,000 damaged app.toml are read or refused", "one was neither");
    arena_destroy(&arena);
    printf("      %d were still valid\n", accepted);
}

// ---- Files

static char g_root[600]; // A folder of this process

static void at_root(const char *path, wchar_t *wide, size_t size) {
    char full[1024];
    snprintf(full, sizeof(full), "%s/%s", g_root, path);
    MultiByteToWideChar(CP_UTF8, 0, full, -1, wide, (int)size);
}

static bool write_file(const char *path, const char *text, size_t length) {
    wchar_t wide[1024];
    at_root(path, wide, 1024);
    for (wchar_t *slash = wide + strlen(g_root) / 2; (slash = wcschr(slash + 1, L'/')) != nullptr; *slash = L'/') {
        *slash = 0;
        CreateDirectoryW(wide, nullptr); // Usually fails because it is there
    }
    DWORD  written = 0;
    HANDLE file    = CreateFileW(wide, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool   ok =
        file != INVALID_HANDLE_VALUE && WriteFile(file, text, (DWORD)length, &written, nullptr) && written == length;
    CloseHandle(file);
    return ok;
}

static bool write_app(const char *app, const char *path, const char *text) {
    char full[200];
    snprintf(full, sizeof(full), "%s/%s", app, path);
    return write_file(full, text, strlen(text));
}

static const char *folder_of(const char *app) {
    static char folder[1024];
    snprintf(folder, sizeof(folder), "%s/%s", g_root, app);
    return folder;
}

static bool create_root(void) {
    wchar_t temp[400], root[500];
    DWORD   length = GetTempPathW(400, temp);
    swprintf(root, 500, L"%lslunette-tést-%lu", temp, GetCurrentProcessId());
    return length > 0 && length < 400 && CreateDirectoryW(root, nullptr) &&
           WideCharToMultiByte(CP_UTF8, 0, root, -1, g_root, sizeof(g_root), nullptr, nullptr) > 0;
}

static void remove_root(void) {
    wchar_t root[600], command[700];
    MultiByteToWideChar(CP_UTF8, 0, g_root, -1, root, 600);
    swprintf(command, 700, L"rmdir /s /q \"%ls\"", root); // Removes links, but not what they lead to
    _wsystem(command);
}

static bool open_package(Arena *arena, Package *package, const char *app, Error *error) {
    arena_reset(arena, 0);
    *error = (Error){};
    return package_open(package, arena, folder_of(app), ALL, 3, error);
}

static void check_files(void) {
    Arena   arena;
    Package package;
    Error   error;
    wchar_t link[1024], target[1024], command[2200];
    bool    ok = arena_create(&arena, 64 << 20);

    ok = ok && write_app("files", "app.toml", "\xEF\xBB\xBFname = 'files'") &&
         write_app("files", "main.lua", "\xEF\xBB\xBFreturn 1") && write_app("files", "ui/mixer.lua", "return 2") &&
         write_app("files", "ui/deep/naïve.lua", "") && write_app("files", ".git/hidden.lua", "x") &&
         write_app("files", "notes.txt", "x") && write_app("files", "a.b.lua", "x") &&
         write_app("outside", "secret.lua", "x");
    at_root("files/link", link, 1024);
    at_root("outside", target, 1024);
    for (wchar_t *c = link; *c != 0; c++) {
        *c = *c == L'/' ? L'\\' : *c;
    }
    for (wchar_t *c = target; *c != 0; c++) {
        *c = *c == L'/' ? L'\\' : *c;
    }
    swprintf(command, 2200, L"mklink /J \"%ls\" \"%ls\" >nul", link, target);
    ok = ok && _wsystem(command) == 0 && GetFileAttributesW(link) != INVALID_FILE_ATTRIBUTES;
    check(ok, "an app is written to the disk", "it is not");

    ok = open_package(&arena, &package, "files", &error);
    check(ok && strcmp(package.name, "files") == 0, "it is read, also with a byte order mark", error.message);
    check(ok && package.folder[1] == ':' && strchr(package.folder, '/') == nullptr &&
              strcmp(package.folder + strlen(package.folder) - 6, "\\files") == 0,
          "its full path is known", ok ? package.folder : "");
    char paths[300] = "";
    for (size_t i = 0; i < package.source_count; i++) {
        strcat(strcat(paths, package.sources[i].path), " ");
    }
    check(strcmp(paths, "a.b.lua main.lua ui/deep/naïve.lua ui/mixer.lua ") == 0,
          "all its Lua files are found, but not hidden ones and what a link leads to", paths);
    const Source *main_file = package_find(&package, text_of("main")),
                 *mixer     = package_find(&package, text_of("ui.mixer"));
    check(main_file != nullptr && text_equals(main_file->text, "return 1") && mixer != nullptr &&
              text_equals(mixer->text, "return 2") && package_find(&package, text_of("ui.deep.naïve")) != nullptr,
          "names with dots find files in folders", "they do not");
    static const char *const NONE[] = { "",          "a.b",         "ui/mixer", "ui\\mixer", "Main",
                                        "main.lua",  "ui",          "ui.",      ".main",     "..outside.secret",
                                        "../secret", "link.secret", "notes",    "ui..mixer", "maın",
                                        "ui.mixer ", "main\n" };
    for (size_t i = 0; i < sizeof(NONE) / sizeof(NONE[0]); i++) {
        ok = ok && package_find(&package, text_of(NONE[i])) == nullptr;
    }
    check(ok && package_find(&package, (Text){ "main\0", 5 }) == nullptr, "other names find nothing", "one does");

    static char big[(64 << 10) + 1];
    memset(big, '#', sizeof(big));
    check(!open_package(&arena, &package, "missing", &error) && strcmp(error.code, "not_found") == 0 &&
              strstr(error.message, "missing/app.toml") != nullptr,
          "a missing folder is refused", error.message);
    ok = write_app("empty", "app.toml", "name = 'empty'");
    check(ok && !open_package(&arena, &package, "empty", &error) && strstr(error.message, "has no main.lua") != nullptr,
          "an app without main.lua is refused", error.message);
    ok = write_file("big/app.toml", big, sizeof(big));
    check(ok && !open_package(&arena, &package, "big", &error) && strcmp(error.code, "too_large") == 0,
          "a huge app.toml is refused", error.message);
    ok = write_app("deep", "app.toml", "name = 'deep'") && write_app("deep", "main.lua", "") &&
         write_app("deep", "1/2/3/4/5/6/7/8/9/10/11/12/13/14/15/16/17/a.lua", "");
    check(ok && !open_package(&arena, &package, "deep", &error) && strstr(error.message, "folders deep") != nullptr,
          "folders without end are refused", error.message);

    const char *const *found;
    size_t             count;
    check(file_find(&arena, folder_of("files"), ".lua", 4, &found, &count, &error) && count == 4 &&
              !file_find(&arena, folder_of("files"), ".lua", 3, &found, &count, &error) &&
              strcmp(error.code, "too_large") == 0,
          "too many files are refused", error.message);
    Text text;
    ok = write_app("files", "empty.txt", "") && file_read(&arena, folder_of("files/empty.txt"), 0, &text, &error);
    check(ok && text.length == 0, "an empty file is fine", error.message);
    check(!file_read(&arena, "a\xFF", 10, &text, &error) && !file_read(&arena, folder_of("files"), 10, &text, &error),
          "a path that is not text and a folder are refused", "they are not");
    arena_destroy(&arena);
}

// The arena is full at every possible point
static void check_low_memory(void) {
    int  refused = 0, finished = 0;
    bool ok = true;
    for (size_t taken = 0; taken < 80 << 10; taken += 200) {
        Arena   arena;
        Package package;
        Error   error = {};
        ok            = ok && arena_create(&arena, 128 << 10);
        size_t fill   = (128 << 10) - (80 << 10) + taken - 32;
        ok            = ok && arena_push(&arena, fill, 1) != nullptr;
        if (package_open(&package, &arena, folder_of("files"), ALL, 3, &error)) {
            finished++;
        } else {
            refused++;
            ok = ok && error.code != nullptr && strcmp(error.code, "no_memory") == 0;
        }
        arena_destroy(&arena);
    }
    char text[100];
    snprintf(text, sizeof(text), "little memory: %d times refused, %d times enough", refused, finished);
    check(ok && refused > 0 && finished > 0, text, "it was refused for another reason");
}

// ---- require

#define SOURCE(path, text) { path, { text, sizeof(text) - 1 } }

static const Source SOURCES[] = {
    SOURCE("broken.lua", "local x =\n= 1"),
    SOURCE("bytecode.lua", "\x1BLua"),
    SOURCE("circle/a.lua", "return require 'circle.b'"),
    SOURCE("circle/b.lua", "return require 'circle.a'"),
    SOURCE("count.lua", "loads = (loads or 0) + 1 return { name = ... }"),
    SOURCE("fails.lua", "tries = (tries or 0) + 1 if tries < 3 then error('try ' .. tries) end return tries"),
    SOURCE("needs.lua", "return require('count')"),
    SOURCE("no.lua", "return false"),
    SOURCE("nothing.lua", "runs = (runs or 0) + 1"),
    SOURCE("self.lua", "coroutine.wrap(function() require 'self' end)()"),
    SOURCE("slow.lua", "while true do end"),
    SOURCE("starts.lua", "return async.start(function() time.sleep(0) return 7 end)"),
    SOURCE("waits.lua", "time.sleep(0)"),
};
static const Package REQUIRED = { .name         = "test",
                                  .sources      = SOURCES,
                                  .source_count = sizeof(SOURCES) / sizeof(SOURCES[0]) };

static void check_require(void) {
    static const struct {
        const char *what, *code, *expected; // nullptr: it succeeds
    } CASES[] = {
        { "a file runs once",
          "local a, b = require 'count', require 'needs' assert(a == b and loads == 1 and a.name == 'count')",
          nullptr },
        { "a file that returns nothing gives true",
          "assert(require 'nothing' == true and require 'nothing' == true and runs == 1)", nullptr },
        { "false is kept as well", "assert(require 'no' == false and require 'no' == false)", nullptr },
        { "a file that failed runs again",
          "for i = 1, 2 do local ok, e = pcall(require, 'fails') assert(not ok and e == 'fails.lua:1: try ' .. i, e) "
          "end\n"
          "assert(require 'fails' == 3 and require 'fails' == 3)",
          nullptr },
        { "a file can start tasks", "assert(require('starts'):wait() == 7)", nullptr },
        { "a missing file", "require 'ui.mixer'", "the app has no file ui/mixer.lua" },
        { "a file outside", "require '../count'", "the app has no file" },
        { "no name", "require()", "bad argument #1 to 'require'" },
        { "a number", "require(1)", "bad argument #1 to 'require'" },
        { "a mistake in a file", "require 'broken'", "broken.lua:2: unexpected symbol" },
        { "bytecode", "require 'bytecode'", "attempt to load a binary chunk" },
        { "a circle", "require 'circle.a'", "circle/a.lua needs itself" },
        { "a circle through a coroutine", "require 'self'", "C stack overflow" },
        { "a file that waits", "require 'waits'", "time.sleep waits, which works only in a task" },
        { "a file without end", "pcall(require, 'slow')", "took longer than 200 ms" },
        { "all of it goes on after a file without end", "assert(require 'count')", nullptr },
    };
    App       app;
    Scheduler scheduler;
    Error     error = {};
    Host     *host  = host_create(&(HostLimits){ .memory_max = 32 << 20, .soft_ms = 200, .hard_ms = 20'000 });
    bool      ok    = app_open(&app, &REQUIRED) && host != nullptr;
    scheduler_open(&scheduler, host, &app);
    ok = ok && bind_modules(&scheduler, ALL, 3, &error);
    check(ok, "files in memory", error.message);
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]) && ok; i++) {
        lua_State *L        = host_state(host);
        int        failures = scheduler.failures;
        bool       started  = host_load(L, "@test.lua", CASES[i].code, strlen(CASES[i].code)) == HOST_OK &&
                              scheduler_start(&scheduler, 0) != nullptr;
        while (started && scheduler_turn(&scheduler, true)) {}
        bool failed = scheduler.failures > failures;
        check(started && failed == (CASES[i].expected != nullptr) &&
                  (!failed || strstr(host_error(host), CASES[i].expected) != nullptr),
              CASES[i].what, failed ? host_error(host) : "wrong");
    }
    scheduler_close(&scheduler);
    host_destroy(host);
    app_close(&app);
}

// ---- Commands

static int   g_streams[2]; // The real standard output and error
static FILE *g_captured;

static void capture(void) {
    fflush(stdout);
    g_captured = tmpfile();
    for (int i = 0; i < 2; i++) {
        g_streams[i] = _dup(i + 1);
        _dup2(_fileno(g_captured), i + 1);
    }
}

static const char *captured(void) {
    static char text[4096];
    fflush(stdout);
    fflush(stderr);
    for (int i = 0; i < 2; i++) {
        _dup2(g_streams[i], i + 1);
        _close(g_streams[i]);
    }
    rewind(g_captured);
    text[fread(text, 1, sizeof(text) - 1, g_captured)] = 0;
    fclose(g_captured);
    return text;
}

static void check_commands(void) {
    static const struct {
        const char *what, *main, *other;
        bool        checks, runs;
        const char *check_says, *run_says; // Part of what is written
    } CASES[] = {
        { "arguments", "print(select('#', ...), ...)", "", true, true, "files are fine", "2\ta b\té" },
        { "tasks go on when main.lua has ended", "async.start(function() time.sleep(0.02) print('later') end)", "",
          true, true, "files are fine", "later" },
        { "an app that fails", "error('oops')", "", true, false, "files are fine", "[app] error: main.lua:1: oops" },
        { "an app ends if main.lua fails", "async.start(time.sleep, 1000) time.sleep(0) error('oops')", "", true, false,
          "files are fine", "oops" },
        { "but not if another task fails",
          "async.start(function() error('oops') end) time.sleep(0.02) print('went on')", "", true, false,
          "files are fine", "went on" },
        { "a task that fails while the app closes",
          "async.start(function() local x <close> = setmetatable({}, { __close = function() error('late') end })\n"
          "time.sleep(1000) end) time.sleep(0) error('oops')",
          "", true, false, "files are fine", "late" },
        { "yielding in main.lua", "async.start(time.sleep, 1000) coroutine.yield()", "", true, false, "files are fine",
          "coroutine.yield in a task" },
        { "a mistake in main.lua", "x = = 1", "", false, false, "main.lua:1: unexpected symbol",
          "main.lua:1: unexpected" },
        { "a mistake in a file nobody uses", "", "\n\nif", false, true, "other.lua:3: ", "" },
        { "a wrong name", "local function f()\ntiem.sleep(1) end", "", false, true,
          "main.lua:2: variable 'tiem' not declared (write _G.name", "" },
        { "wrong names in two files", "y = 1", "x = 1", false, true, "other.lua:1: variable 'x' not declared", "" },
        { "globals with _G", "_G.count = 1 _G.count = _G.count + 1 print(_G.count, _VERSION, require 'other')",
          "return _G.count", true, true, "app: 2 files are fine", "2\tLua 5.5\t2" },
        { "declared globals", "global count, print count = 1 print(count + 1)", "", true, true, "fine", "2" },
        { "Lua itself wants all names declared after one", "global count print(count)", "", false, false,
          "variable 'print' not declared", "variable 'print' not declared" },
        { "all globals", "global * x = 1", "", true, true, "fine", "" },
        { "no libraries that lead out", "assert(not io and not os and not package and not debug and not dofile)", "",
          false, true, "variable 'io' not declared", "" },
    };
    bool ok = write_app("app", "app.toml", "name = 'app'");
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]); i++) {
        ok = ok && write_app("app", "main.lua", CASES[i].main) && write_app("app", "other.lua", CASES[i].other);
        capture();
        bool        checks = run_check(folder_of("app"));
        const char *text   = captured();
        char        what[200];
        snprintf(what, sizeof(what), "check: %s", CASES[i].what);
        check(ok && checks == CASES[i].checks && strstr(text, CASES[i].check_says) != nullptr, what, text);
        capture();
        ULONGLONG before = GetTickCount64();
        bool      runs   = run_app(folder_of("app"), (const char *const[]){ "a b", "é" }, 2);
        text             = captured();
        snprintf(what, sizeof(what), "run: %s", CASES[i].what);
        check(runs == CASES[i].runs && strstr(text, CASES[i].run_says) != nullptr && GetTickCount64() - before < 5'000,
              what, text);
    }
    ok = write_app("app", "app.toml", "name = 'app'\n[capabilities]\naudio.play = true");
    capture();
    bool        runs = run_app(folder_of("app"), nullptr, 0) || run_check(folder_of("app"));
    const char *text = captured();
    check(ok && !runs && strstr(text, "[lunette] error: app.toml: (line 3) there is no capability") != nullptr,
          "an app that cannot start says why", text);
}

static void check_cycles(void) {
    constexpr int COUNT  = HAS_ASAN ? 200 : 2'000;
    Growth        growth = {};
    bool          ok = write_app("cycle", "app.toml", "name = 'cycle'") &&
                       write_app("cycle", "main.lua", "async.start(time.sleep, 100) require 'other' error('end')") &&
                       write_app("cycle", "other.lua", "");
    for (int i = 0; i < COUNT && ok; i++) {
        capture();
        ok = !run_app(folder_of("cycle"), nullptr, 0);
        ok = strstr(captured(), "main.lua:1: end") != nullptr && ok;
        growth_note(&growth, i, COUNT);
    }
    growth_check(&growth, ok, COUNT, "apps from the disk");
}

int main(void) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    check_manifests();
    check_damaged_manifests();
    if (create_root()) {
        check_files();
        check_low_memory();
        check_commands();
        check_cycles();
        remove_root();
    } else {
        check(false, "a folder for the tests", "Windows refuses to create it");
    }
    check_require();
    return test_end();
}
