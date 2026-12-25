// The module process: running other programs. This program also plays the other program
#include "script_test.h"

#include <fcntl.h>
#include <io.h>
#include <shellapi.h>

// ---- As the other program

static int play(int count, wchar_t **arguments) {
    const wchar_t *what = arguments[2];
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stdin), _O_BINARY);
    if (wcscmp(what, L"arguments") == 0) {
        for (int i = 3; i < count; i++) {
            char text[1000];
            WideCharToMultiByte(CP_UTF8, 0, arguments[i], -1, text, sizeof(text), nullptr, nullptr);
            printf("[%s]", text);
        }
    } else if (wcscmp(what, L"both") == 0) { // More than any pipe holds, on both at once
        for (int i = 0; i < 200'000; i++) {
            putchar('o');
            fputc('e', stderr);
        }
    } else if (wcscmp(what, L"copy") == 0) {
        for (int c; (c = getchar()) != EOF;) {
            putchar(c);
        }
    } else if (wcscmp(what, L"code") == 0) {
        return (int)wcstol(arguments[3], nullptr, 0);
    } else if (wcscmp(what, L"sleep") == 0) {
        Sleep(20'000);
    } else if (wcscmp(what, L"much") == 0) {
        static char block[1 << 20];
        for (int i = 0; i < 70; i++) {
            fwrite(block, 1, sizeof(block), stdout);
        }
    } else if (wcscmp(what, L"folder") == 0) {
        wchar_t folder[500];
        char    text[1500];
        GetCurrentDirectoryW(500, folder);
        WideCharToMultiByte(CP_UTF8, 0, folder, -1, text, sizeof(text), nullptr, nullptr);
        fputs(text, stdout);
    } else if (wcscmp(what, L"child") == 0) { // Leaves one behind that keeps the output open for longer than we do
        wchar_t             command[1200];
        STARTUPINFOW        startup = { .cb         = sizeof(startup),
                                        .dwFlags    = STARTF_USESTDHANDLES,
                                        .hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE) };
        PROCESS_INFORMATION info;
        swprintf(command, 1200, L"\"%ls\" play %ls", arguments[0], arguments[3]);
        CreateProcessW(nullptr, command, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &info);
        printf("%lu", info.dwProcessId);
        fflush(stdout);
        if (wcscmp(arguments[4], L"stay") == 0) {
            Sleep(20'000);
        }
    } else if (wcscmp(what, L"nap") == 0) {
        Sleep(6'000);
    } else if (wcscmp(what, L"write") == 0) {
        FILE *file = _wfopen(arguments[3], L"w");
        fputs("done", file);
        fclose(file);
    }
    return 0;
}

// ---- Scripts. ME is this program

#define FAILS(call, code) "do local v, e = " call " assert(v == nil and e.code == '" code "', tostring(e or v)) end\n"

static const Script SCRIPTS[] = {
    { "a program runs",
      "local r = assert(process.run(ME, { 'play', 'arguments', 'a' }))\n"
      "assert(r.code == 0 and r.output == '[a]' and r.errors == '')",
      nullptr },
    { "arguments arrive as they are",
      "local all = { '', ' ', 'a b', '\"', 'a\"b', '\\\\', 'a\\\\', 'a b\\\\', '\\\\\"', 'a\\\\\\\\\" b', '%PATH%', "
      "'&|<>^', 'é日本😀', "
      "'--x=\"y z\"', 'tab\\there', 'line\\nbreak' }\n"
      "local r = assert(process.run(ME, { 'play', 'arguments', table.unpack(all) }))\n"
      "assert(r.output == '[' .. table.concat(all, '][') .. ']', r.output)",
      nullptr },
    { "the exit code",
      "assert(process.run(ME, { 'play', 'code', '7' }).code == 7)\n"
      "assert(process.run(ME, { 'play', 'code', '-1' }).code == 0xFFFFFFFF)",
      nullptr },
    { "output and errors at the same time",
      "local r = assert(process.run(ME, { 'play', 'both' })) assert(#r.output == 200000 and r.errors == "
      "('e'):rep(65536))",
      nullptr },
    { "input is passed on",
      "local text = ('line\\n\\0'):rep(100000) assert(process.run(ME, { 'play', 'copy' }, { input = text }).output == "
      "text)\n"
      "assert(process.run(ME, { 'play', 'copy' }).output == '')\n"
      "assert(process.run(ME, { 'play', 'code', '3' }, { input = text }).code == 3)",
      nullptr },
    { "a time limit",
      "local t = time.now()\n" FAILS("process.run(ME, { 'play', 'sleep' }, { timeout = 0.2 })",
                                     "timeout") "assert(time.now() - t < 5)",
      nullptr },
    { "too much output", FAILS("process.run(ME, { 'play', 'much' })", "too_large"), nullptr },
    { "the folder where it runs",
      "assert(process.run(ME, { 'play', 'folder' }, { folder = 'C:/Windows' }).output:lower() == "
      "'c:\\\\windows')\n" FAILS("process.run(ME, {}, { folder = 'C:/none/none' })", "not_found"),
      nullptr },
    { "what it leaves behind goes on, and does not hold us up",
      "local t = time.now() local r = assert(process.run(ME, { 'play', 'child', 'nap', 'go' }))\n"
      "assert(time.now() - t < 5 and is_running(tonumber(r.output)))",
      nullptr },
    { "closing the task ends the program and what it has started",
      "while count_running() > 0 do time.sleep(0.1) end\n"
      "local task = async.start(function() process.run(ME, { 'play', 'child', 'sleep', 'stay' }) end)\n"
      "until_running(2) task:close() until_running(0)",
      nullptr },
    { "many at the same time",
      "local tasks = {} for i = 1, 20 do tasks[i] = async.start(process.run, ME, { 'play', 'arguments', tostring(i) }) "
      "end\n"
      "for i, t in ipairs(tasks) do assert(t:wait().output == '[' .. i .. ']') end",
      nullptr },
    { "a program that goes on by itself",
      "local id = assert(process.start(ME, { 'play', 'sleep' })) assert(is_running(id))\n"
      "assert(process.stop(id)) for i = 1, 50 do if not is_running(id) then break end time.sleep(0.05) end\n"
      "assert(not is_running(id))\n" FAILS("process.stop(id)", "not_found"),
      nullptr },
    { "names are found in PATH",
      "assert(process.run('where.exe', { '/?' }).code == 0 and process.run('WHERE', { '/?' }))", nullptr },
    { "a name that is not there", FAILS("process.run('lunette-none')", "not_found"), nullptr },
    { "programs that are not listed",
      FAILS("process.run('cmd', { '/c', 'exit' })", "denied") FAILS("process.run('C:/Windows/System32/where.exe')",
                                                                    "denied") FAILS("process.start('cmd')", "denied")
          FAILS("process.run('where.exe.exe')", "denied") "local _, e = process.run('cmd') assert(e.message == "
                                                          "\"'process.run' in app.toml does not list cmd\", e.message)",
      nullptr },
    { "names that lead elsewhere",
      FAILS("process.run('./where')", "invalid") FAILS("process.run('../where')", "invalid")
          FAILS("process.run('')", "invalid") FAILS("process.run('where\\0')", "invalid"),
      nullptr },
    { "scripts are no programs",
      FAILS("process.run('C:/lunette/x.bat')", "invalid") FAILS("process.run('C:/lunette/x')", "invalid"), nullptr },
    { "an argument with a zero", FAILS("process.run(ME, { 'a\\0b' })", "invalid"), nullptr },
    { "arguments that are too long", FAILS("process.run(ME, { ('x'):rep(40000) })", "too_large"), nullptr },
    { "a wrong time limit", "process.run(ME, {}, { timeout = 0 })", "0 is no time limit" },
    { "a wrong option", "process.run(ME, {}, { time = 1 })", "options has no field 'time'" },
    { "only addresses can be opened",
      "for _, url in ipairs { 'calc.exe', 'C:/Windows/System32/calc.exe', 'file:///C:/x', 'ms-settings:', 'https://a "
      "b', 'https://a\"b', "
      "'javascript:1', '', 'HTTPS://é' } do local v, e = process.open(url) assert(v == nil and e.code == 'invalid', "
      "url) end",
      nullptr },
    { "Windows cannot be stopped", "process.stop(4)", "4 is no process that can be stopped" },
    { "nor can a negative number", "process.stop(-1)", "-1 is no process" },
    { "a list of programs",
      "local n = 0 for _, p in ipairs(assert(process.list())) do assert(p.id >= 0 and p.name ~= '') n = n + 1 end "
      "assert(n > 20)",
      nullptr },
};

static const char HELPERS[] =
    "_G.is_running = function(id) for _, p in ipairs(process.list()) do if p.id == id then return true end end return "
    "false end\n"
    "_G.count_running = function() local me, n = ME:match('[^/]*$'), 0\n"
    "for _, p in ipairs(process.list()) do n = p.name == me and n + 1 or n end return n - 1 end\n"
    "_G.until_running = function(n) for i = 1, 100 do if count_running() == n then return end time.sleep(0.1) end\n"
    "error('there are still ' .. count_running()) end";

static bool set_me(lua_State *L, char *me, size_t size) {
    wchar_t path[1000];
    DWORD   length = GetModuleFileNameW(nullptr, path, 1000);
    WideCharToMultiByte(CP_UTF8, 0, path, -1, me, (int)size, nullptr, nullptr);
    for (char *c = me; *c != 0; c++) {
        *c = *c == '\\' ? '/' : *c;
    }
    if (L != nullptr) {
        lua_pushstring(L, me);
        lua_setglobal(L, "ME");
    }
    return length > 0 && length < 1000;
}

int main(void) {
    int       count;
    wchar_t **arguments = CommandLineToArgvW(GetCommandLineW(), &count); // `main` would get another code page
    if (count > 2 && wcscmp(arguments[1], L"play") == 0) {
        return play(count, arguments);
    }
    setvbuf(stdout, nullptr, _IONBF, 0);
    char    me[3000];
    Running running;
    set_me(nullptr, me, sizeof(me));
    Text    programs[] = { text_of(me), text_of("where"), text_of("lunette-none"), text_of("C:/lunette/x.bat"),
                           text_of("C:/lunette/x") };
    Grant   grants[]   = { { .capability = "process.run", .values = programs, .count = 5 },
                           { .capability = "process.list", .is_all = true },
                           { .capability = "process.stop", .is_all = true },
                           { .capability = "process.open", .is_all = true } };
    Package package    = { .name = "test", .grants = grants, .grant_count = 4 };
    if (running_start(&running, &package) && set_me(host_state(running.host), me, sizeof(me))) {
        check(running_run(&running, HELPERS), "helpers", host_error(running.host));
        running_check(&running, SCRIPTS, sizeof(SCRIPTS) / sizeof(SCRIPTS[0]));
    }
    running_stop(&running);
    package.grant_count           = 0;
    static const Script NOTHING[] = {
        { "without capabilities, running is refused", FAILS("process.run('where')", "denied"), nullptr },
        { "and so is the rest", "process.list()", "process.list needs the capability 'process.list'" },
        { "stopping as well", "process.stop(5000)", "needs the capability 'process.stop'" },
        { "and opening", "process.open('https://example.com')", "needs the capability 'process.open'" },
    };
    if (running_start(&running, &package)) {
        running_check(&running, NOTHING, 4);
    }
    running_stop(&running);
    return test_end();
}
