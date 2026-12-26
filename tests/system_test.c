// The modules pipe, clipboard, power, system and notification. What would disturb the user is not done here: the PC is
// not locked, no notification appears, and the clipboard is one of our own
#include "script_test.h"

#include <lauxlib.h>

// ---- A program that listens at a pipe. It answers each line by what it says

static wchar_t g_pipe[100];

static void say(HANDLE pipe, const char *text, size_t length) {
    DWORD done;
    WriteFile(pipe, text, (DWORD)length, &done, nullptr);
}

static DWORD WINAPI talk(void *user) {
    static const char LONG_LINE[] = "0123456789abcdef";
    HANDLE            pipe        = user;
    char              line[100'000];
    size_t            length = 0;
    for (DWORD count; ReadFile(pipe, line + length, 1, &count, nullptr) && count == 1;) {
        if (line[length] != '\n') {
            length += length < sizeof(line) - 2;
            continue;
        }
        line[length] = 0;
        if (strcmp(line, "two") == 0) {
            say(pipe, "one\r\ntwo\n", 9);
        } else if (strcmp(line, "pieces") == 0) {
            say(pipe, "a", 1);
            Sleep(200);
            say(pipe, "b\n", 2);
        } else if (strcmp(line, "long") == 0) {
            for (int i = 0; i < 1 << 16; i++) { // 1 MB
                say(pipe, LONG_LINE, 16);
            }
            say(pipe, "\n", 1);
        } else if (strcmp(line, "endless") == 0) {
            DWORD done;
            memset(line, 'x', sizeof(line));
            while (WriteFile(pipe, line, sizeof(line), &done, nullptr)) {}
        } else if (strcmp(line, "end") == 0) {
            say(pipe, "rest", 4);
            break;
        } else if (strcmp(line, "silence") != 0) {
            line[length] = '\n';
            say(pipe, line, length + 1);
        }
        length = 0;
    }
    FlushFileBuffers(pipe);
    DisconnectNamedPipe(pipe);
    CloseHandle(pipe);
    return 0;
}

static DWORD WINAPI listen_for_ever(void *ready) {
    for (;;) {
        HANDLE pipe = CreateNamedPipeW(g_pipe, PIPE_ACCESS_DUPLEX, PIPE_REJECT_REMOTE_CLIENTS, PIPE_UNLIMITED_INSTANCES,
                                       4096, 4096, 0, nullptr);
        SetEvent(ready);
        if (pipe == INVALID_HANDLE_VALUE) {
            return 1;
        }
        if (ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED) {
            CloseHandle(CreateThread(nullptr, 0, talk, pipe, 0, nullptr));
        } else {
            CloseHandle(pipe);
        }
    }
}

// ---- Scripts. NAME is the pipe

#define FAILS(call, code) "do local v, e = " call " assert(v == nil and e.code == '" code "', tostring(e or v)) end\n"
#define CONNECT "local p <close> = assert(pipe.connect(NAME))\n"

static const Script SCRIPTS[] = {
    { "lines go out and come back",
      CONNECT "for i = 1, 100 do assert(p:write('é ' .. i .. '\\n')) assert(p:read_line() == 'é ' .. i) end", nullptr },
    { "two lines at once", CONNECT "p:write('two\\n') assert(p:read_line() == 'one' and p:read_line() == 'two')",
      nullptr },
    { "an empty line", CONNECT "p:write('\\n') assert(p:read_line() == '')", nullptr },
    { "a line in pieces, and nothing is lost after a time limit",
      CONNECT "p:write('pieces\\n')\n" FAILS("p:read_line(0.05)", "timeout") "assert(p:read_line(5) == 'ab')",
      nullptr },
    { "a long line",
      CONNECT "p:write('long\\n') local l = assert(p:read_line()) assert(l == ('0123456789abcdef'):rep(1 << 16))",
      nullptr },
    { "a line without end", CONNECT "p:write('endless\\n')\n" FAILS("p:read_line()", "too_large"), nullptr },
    { "the other program goes",
      CONNECT "p:write('end\\n')\n" FAILS("p:read_line()", "closed") FAILS("p:read_line()", "closed"), nullptr },
    { "closing while a task reads",
      "local p = assert(pipe.connect(NAME)) local t = async.start(function() return p:read_line() end)\n"
      "time.sleep(0.05) p:close() local v, e = t:wait() assert(v == nil and e.code == 'closed', tostring(e))",
      nullptr },
    { "closing the task that reads",
      CONNECT "local t = async.start(function() return p:read_line() end) time.sleep(0.05) t:close() time.sleep(0.05)\n"
              "p:write('still\\n') assert(p:read_line(5) == 'still')",
      nullptr },
    { "two readers",
      CONNECT "local t = async.start(function() return p:read_line() end) time.sleep(0.02) p:read_line()",
      "another task reads from this pipe already" },
    { "one that is closed", "local p = assert(pipe.connect(NAME)) p:close() p:write('x')", "closed" },
    { "nobody listens", FAILS("pipe.connect('lunette-test-none')", "not_found"), nullptr },
    { "names that are not listed",
      FAILS("pipe.connect('wmstack')", "denied") FAILS("pipe.connect('lunette-tes')", "denied")
          FAILS("pipe.connect('lunette-exact2')", "denied") FAILS("pipe.connect('lunette-exact')", "not_found"),
      nullptr },
    { "names that lead elsewhere",
      "for _, n in ipairs { '', 'a/b', 'a\\\\b', '..\\\\x', 'a*', 'a\\0b', ('x'):rep(201) } do\n"
      "local v, e = pipe.connect(n) assert(v == nil and e.code == 'invalid', n) end",
      nullptr },
    { "a wrong time limit", CONNECT "p:read_line(-1)", "-1 is no time limit" },
    { "text goes through the clipboard",
      "for _, t in ipairs { 'plain', 'é日本😀\\r\\nline', '', ('x'):rep(1 << 20) } do\n"
      "assert(clipboard.write(t)) local r, e = clipboard.read() assert(r == t, tostring(e)) end",
      nullptr },
    { "a zero for the clipboard", "clipboard.write('a\\0b')", "must not have a zero" },
    { "the state of the power",
      "local s = power.status() assert(type(s.plugged_in) == 'boolean' and type(s.saver) == 'boolean')\n"
      "assert(s.percent == nil or (s.percent >= 0 and s.percent <= 100))",
      nullptr },
    { "staying awake",
      "local a <close> = assert(power.keep_awake('a test')) local b = assert(power.keep_awake('é', true)) b:close()",
      nullptr },
    { "staying awake without a reason", "power.keep_awake('')", "a reason has 1 to 200 bytes" },
    { "monitors",
      "local all, first = system.monitors(), 0 for _, m in ipairs(all) do first = first + (m.is_primary and 1 or 0)\n"
      "assert(m.width > 0 and m.height >= m.work_height and m.scale >= 1 and m.name ~= '') end assert(#all == 0 or "
      "first == 1)",
      nullptr },
    { "how Windows is set up",
      "local i = system.info() assert(i.build > 10000 and #i.language >= 2 and i.processors > 0)", nullptr },
    { "how busy the PC is",
      "local m <close> = system.meter() local t = time.now() while time.now() - t < 0.4 do end\n"
      "local r = m:read() local sum = 0 for _, c in ipairs(r.cores) do assert(c >= 0 and c <= 1, c) sum = sum + c end\n"
      "assert(#r.cores == system.info().processors and sum > 0.3, sum) assert(math.abs(r.cpu - sum / #r.cores) < "
      "1e-6)\n"
      "assert(r.memory > 1e8 and r.memory < r.memory_total)\n"
      "for _, k in ipairs { 'disk_read', 'disk_written', 'received', 'sent' } do assert(r[k] >= 0 and r[k] < 1e12, k) "
      "end",
      nullptr },
    { "what is written to the disk is counted",
      "local m <close> = system.meter() time.sleep(0.15) m:read() WRITE() time.sleep(0.15)\n"
      "local w = m:read().disk_written assert(w > 8e6, w)",
      nullptr },
    { "a meter that is read too soon says the same again",
      "local m <close> = system.meter() time.sleep(0.15) local a = m:read() local b = m:read()\n"
      "assert(a.cpu == b.cpu and a.received == b.received and a.disk_read == b.disk_read and #b.cores == #a.cores)",
      nullptr },
    { "a meter that is closed", "local m = system.meter() m:close() m:read()", "it is closed" },
    { "how long nobody was here", "assert(system.idle() >= 0)", nullptr },
    { "a title that is too long", "notification.show(('x'):rep(1001))", "can each have 1000 bytes" },
};

static const Script NOTHING[] = {
    { "without capabilities, no pipe", FAILS("pipe.connect(NAME)", "denied"), nullptr },
    { "nor reading the clipboard", "clipboard.read()", "needs the capability 'clipboard.read'" },
    { "nor writing it", "clipboard.write('x')", "needs the capability 'clipboard.write'" },
    { "nor staying awake", "power.keep_awake('x')", "needs the capability 'power.keep_awake'" },
    { "nor locking", "power.lock()", "needs the capability 'power.control'" },
    { "nor sleeping", "power.sleep()", "needs the capability 'power.control'" },
    { "nor signing out", "power.sign_out()", "needs the capability 'power.control'" },
    { "nor restarting", "power.restart()", "needs the capability 'power.control'" },
    { "nor shutting down", "power.shut_down()", "needs the capability 'power.control'" },
    { "nor notifications", "notification.show('x')", "needs the capability 'notification.show'" },
};

// 16 MB that really go to the disk
static int l_write(lua_State *L) {
    constexpr DWORD SIZE = 16 << 20;
    wchar_t         folder[MAX_PATH], path[MAX_PATH] = L"";
    DWORD           done  = 0;
    void           *block = VirtualAlloc(nullptr, SIZE, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    GetTempPathW(MAX_PATH, folder);
    GetTempFileNameW(folder, L"lun", 0, path);
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    WriteFile(file, block, SIZE, &done, nullptr);
    CloseHandle(file);
    VirtualFree(block, 0, MEM_RELEASE);
    return done == SIZE ? 0 : luaL_error(L, "nothing was written");
}

static void set_name(Running *running, const char *name) {
    lua_register(host_state(running->host), "WRITE", l_write);
    lua_pushstring(host_state(running->host), name);
    lua_setglobal(host_state(running->host), "NAME");
}

int main(void) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (!leave_desktop()) {
        check(false, "a clipboard of our own", "Windows refuses it, so nothing is tested");
        return test_end();
    }
    char  name[64];
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    snprintf(name, sizeof(name), "lunette-test-%lu", GetCurrentProcessId());
    swprintf(g_pipe, 100, L"\\\\.\\pipe\\%hs-%lu", name, session);
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CloseHandle(CreateThread(nullptr, 0, listen_for_ever, ready, 0, nullptr));
    WaitForSingleObject(ready, 5'000);

    Text    pipes[]  = { text_of("lunette-test-*"), text_of("lunette-exact") };
    Grant   grants[] = { { .capability = "pipe.connect", .values = pipes, .count = 2 },
                         { .capability = "clipboard.read", .is_all = true },
                         { .capability = "clipboard.write", .is_all = true },
                         { .capability = "power.keep_awake", .is_all = true },
                         { .capability = "notification.show", .is_all = true } };
    Package package  = { .name = "test", .grants = grants, .grant_count = 5 };
    Running running;
    if (running_start(&running, &package)) {
        set_name(&running, name);
        running_check(&running, SCRIPTS, sizeof(SCRIPTS) / sizeof(SCRIPTS[0]));
    }
    running_stop(&running);
    package.grant_count = 0;
    if (running_start(&running, &package)) {
        set_name(&running, name);
        running_check(&running, NOTHING, sizeof(NOTHING) / sizeof(NOTHING[0]));
    }
    running_stop(&running);
    return test_end();
}
