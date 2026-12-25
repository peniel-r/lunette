// Runs scripts as tasks of an app, for the tests of modules
#ifndef LUNETTE_SCRIPT_TEST_H
#define LUNETTE_SCRIPT_TEST_H

#include "bind/bind.h"
#include "modules/modules.h"
#include "test.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    App       app;
    Host     *host;
    Scheduler scheduler;
} Running;

typedef struct {
    const char *what, *code, *error; // nullptr: it must work
} Script;

static inline bool running_start_with(Running *running, const Package *package, const Module *const *modules,
                                      size_t count) {
    static const HostLimits LIMITS = { .memory_max = 256 << 20, .soft_ms = 10'000, .hard_ms = 20'000 };
    Error                   error  = {};
    running->host                  = nullptr;
    bool ok = app_open(&running->app, package) && (running->host = host_create(&LIMITS)) != nullptr;
    scheduler_open(&running->scheduler, running->host, &running->app);
    ok = ok && bind_modules(&running->scheduler, modules, count, &error);
    check(ok, "an app starts", error.message);
    return ok;
}

static inline bool running_start(Running *running, const Package *package) {
    return running_start_with(running, package, MODULES, MODULE_COUNT);
}

static inline void running_stop(Running *running) {
    scheduler_close(&running->scheduler);
    host_destroy(running->host);
    app_close(&running->app);
}

// Until no task is left. False if one failed, and then host_error has the reason
static inline bool running_run(Running *running, const char *code) {
    int  failures = running->scheduler.failures;
    bool ok       = host_load(host_state(running->host), "@test.lua", code, strlen(code)) == HOST_OK &&
                    scheduler_start(&running->scheduler, 0) != nullptr;
    while (ok && scheduler_turn(&running->scheduler, true)) {}
    return ok && running->scheduler.failures == failures;
}

static inline void running_check(Running *running, const Script *scripts, size_t count) {
    for (size_t i = 0; i < count; i++) {
        bool        ok    = running_run(running, scripts[i].code);
        const char *error = ok ? "no error" : host_error(running->host);
        check(scripts[i].error == nullptr ? ok : !ok && strstr(error, scripts[i].error) != nullptr, scripts[i].what,
              error);
    }
    while (loop_next(running->app.loop, true) != nullptr) {} // Work of tasks that were closed goes on for a moment
    check(running->app.call.used == 0 && running->app.memory == 0, "no memory is left", "there is some");
}

static inline bool is_desktop_hidden(void) {
    wchar_t name[64] = {};
    return GetUserObjectInformationW(GetProcessWindowStation(), UOI_NAME, name, sizeof(name) - sizeof(wchar_t),
                                     nullptr) &&
           wcscmp(name, L"WinSta0") != 0;
}

// Runs this test again on a desktop that nobody sees, and ends with its result. There it returns true. Only a new
// process has all of its threads there, also those that show dialogs. Each window station has a clipboard, so what the
// user has copied stays
static inline bool leave_desktop(void) {
    if (is_desktop_hidden()) {
        return true;
    }
    // Windows gives the same station to every process that asks. So one test at a time, until its process ends
    HANDLE turn = CreateMutexW(nullptr, FALSE, L"Local\\LunetteTestDesktop");
    DWORD  got  = turn == nullptr ? WAIT_FAILED : WaitForSingleObject(turn, 120'000);
    if (got != WAIT_OBJECT_0 && got != WAIT_ABANDONED) {
        return false;
    }
    HWINSTA station  = CreateWindowStationW(nullptr, 0, WINSTA_ALL_ACCESS, nullptr);
    wchar_t name[64] = {}, place[80], file[1024];
    if (station == nullptr || !SetProcessWindowStation(station) || !is_desktop_hidden() ||
        CreateDesktopW(L"Default", nullptr, nullptr, 0, GENERIC_ALL, nullptr) == nullptr ||
        !GetUserObjectInformationW(station, UOI_NAME, name, sizeof(name) - sizeof(wchar_t), nullptr) ||
        GetModuleFileNameW(nullptr, file, 1024) >= 1024) {
        return false;
    }
    swprintf(place, 80, L"%ls\\Default", name);
    // If this process is stopped, the other one ends too
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = { .BasicLimitInformation.LimitFlags =
                                                        JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE };
    HANDLE                               job    = CreateJobObjectW(nullptr, nullptr);
    STARTUPINFOW                         start  = { .cb         = sizeof(start),
                                                    .lpDesktop  = place,
                                                    .dwFlags    = STARTF_USESTDHANDLES,
                                                    .hStdInput  = GetStdHandle(STD_INPUT_HANDLE),
                                                    .hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE),
                                                    .hStdError  = GetStdHandle(STD_ERROR_HANDLE) };
    PROCESS_INFORMATION                  other  = {};
    DWORD                                code   = 1;
    for (DWORD i = 0; i < 3; i++) {
        SetHandleInformation(((HANDLE[]){ start.hStdInput, start.hStdOutput, start.hStdError })[i], HANDLE_FLAG_INHERIT,
                             HANDLE_FLAG_INHERIT);
    }
    if (job == nullptr || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) ||
        !CreateProcessW(file, GetCommandLineW(), nullptr, nullptr, TRUE, CREATE_SUSPENDED, nullptr, nullptr, &start,
                        &other)) {
        return false;
    }
    if (!AssignProcessToJobObject(job, other.hProcess)) {
        TerminateProcess(other.hProcess, 1);
        return false;
    }
    ResumeThread(other.hThread);
    WaitForSingleObject(other.hProcess, INFINITE);
    GetExitCodeProcess(other.hProcess, &code);
    ExitProcess(code);
}

// ---- A folder on the disk for this process

static char g_root[600]; // With / between the names

// As in g_root, and with \ for the commands of Windows
static inline const char *root_path(const char *path, bool backslashes) {
    static char full[4][1024];
    static int  next;
    char       *text = full[next++ % 4];
    snprintf(text, sizeof(full[0]), "%s/%s", g_root, path);
    for (char *c = text; *c != 0 && backslashes; c++) {
        *c = *c == '/' ? '\\' : *c;
    }
    return text;
}

[[gnu::format(printf, 1, 2)]] static inline bool command(const char *format, ...) {
    char    text[3000] = "";
    wchar_t wide[3000];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, 3000);
    return _wsystem(wide) == 0;
}

static inline bool root_write(const char *path, const char *text) {
    wchar_t wide[1024];
    MultiByteToWideChar(CP_UTF8, 0, root_path(path, true), -1, wide, 1024);
    HANDLE file    = CreateFileW(wide, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD  written = 0;
    bool   ok      = file != INVALID_HANDLE_VALUE && WriteFile(file, text, (DWORD)strlen(text), &written, nullptr);
    CloseHandle(file);
    return ok;
}

static inline bool root_create(void) {
    wchar_t temp[400], root[500], full[500];
    DWORD   length = GetTempPathW(400, temp);
    swprintf(root, 500, L"%lslunette-tést-%lu", temp, GetCurrentProcessId());
    if (length == 0 || length >= 400 || !CreateDirectoryW(root, nullptr) || GetLongPathNameW(root, full, 500) == 0) {
        return false;
    }
    WideCharToMultiByte(CP_UTF8, 0, full, -1, g_root, sizeof(g_root), nullptr, nullptr);
    for (char *c = g_root; *c != 0; c++) {
        *c = *c == '\\' ? '/' : *c;
    }
    return true;
}

static inline void root_remove(void) {
    command("rmdir /s /q \"%s\"", root_path("", true)); // Removes links, but not what they lead to
}

#endif
