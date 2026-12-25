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

static inline bool running_start(Running *running, const Package *package) {
    static const HostLimits LIMITS = { .memory_max = 256 << 20, .soft_ms = 10'000, .hard_ms = 20'000 };
    Error                   error  = {};
    running->host                  = nullptr;
    bool ok = app_open(&running->app, package) && (running->host = host_create(&LIMITS)) != nullptr;
    scheduler_open(&running->scheduler, running->host, &running->app);
    ok = ok && bind_modules(&running->scheduler, MODULES, MODULE_COUNT, &error);
    check(ok, "an app starts", error.message);
    return ok;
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
