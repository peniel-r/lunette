#include "run.h"
#include "base/log.h"
#include "bind/bind.h"
#include "kernel/broker.h"
#include "kernel/remote.h"
#include "modules/modules.h"
#include "platform/container.h"

#include <lauxlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>

constexpr size_t PACKAGE_RESERVE = 64 << 20; // More than package_open reads

// For each turn of a task, and for all that Lua holds
static const HostLimits LIMITS = { .memory_max = 256 << 20, .soft_ms = 2'000, .hard_ms = 10'000 };

typedef struct {
    Arena     arena;
    Package   package;
    App       app;
    Host     *host;
    Scheduler scheduler;
} Running;

static void complain(const char *name, const char *message) {
    log_write(name, "error", text_of(message));
}

static void complain_start(const Error *error) {
    char text[sizeof(error->message) + 64];
    snprintf(text, sizeof(text), "%s: %s", error->code != nullptr ? error->op : "start",
             error->code != nullptr ? error->message : "Windows has no memory for the app");
    complain("lunette", text);
}

// The package is there. `outside` is nullptr for an app that is not isolated
static bool start_app(Running *running, Remote *outside, Error *error) {
    bool ok              = app_open(&running->app, &running->package);
    running->app.outside = outside;
    if (ok) {
        running->host = host_create(&LIMITS);
        scheduler_open(&running->scheduler, running->host, &running->app);
        ok = running->host != nullptr && bind_modules(&running->scheduler, MODULES, MODULE_COUNT, error);
    }
    return ok;
}

static bool start(Running *running, const char *folder) {
    Error error = {};
    bool  ok    = arena_create(&running->arena, PACKAGE_RESERVE) &&
                  package_open(&running->package, &running->arena, folder, MODULES, MODULE_COUNT, &error) &&
                  start_app(running, nullptr, &error);
    if (!ok) {
        complain_start(&error);
    }
    return ok;
}

static void stop(Running *running) {
    if (running->host != nullptr) {
        scheduler_close(&running->scheduler);
    }
    host_destroy(running->host);
    app_close(&running->app);
    arena_destroy(&running->arena);
}

typedef struct {
    const char *const *texts;
    int                count;
} Arguments;

static int push_arguments(lua_State *L) {
    const Arguments *arguments = lua_touserdata(L, 1);
    luaL_checkstack(L, arguments->count, "too many arguments");
    for (int i = 0; i < arguments->count; i++) {
        lua_pushstring(L, arguments->texts[i]);
    }
    return arguments->count;
}

static bool start_main(Running *running, Arguments arguments) {
    lua_State    *L     = host_state(running->host);
    const Source *entry = package_find(&running->package, text_of("main"));
    bool          ok    = host_load(L, "@main.lua", entry->text.data, entry->text.length) == HOST_OK;
    if (ok) {
        lua_pushcfunction(L, push_arguments);
        lua_pushlightuserdata(L, &arguments);
        ok = host_call(L, "passing the arguments", 1, LUA_MULTRET) == HOST_OK && lua_checkstack(L, LUA_MINSTACK);
    }
    running->scheduler.main = ok ? scheduler_start(&running->scheduler, arguments.count) : nullptr;
    if (running->scheduler.main == nullptr) {
        complain(running->package.name, host_error(running->host));
    }
    return running->scheduler.main != nullptr;
}

static bool run_to_end(Running *running, bool ok, Arguments arguments) {
    ok = ok && start_main(running, arguments);
    while (ok && scheduler_turn(&running->scheduler, true) && !running->scheduler.main_failed) {}
    stop(running);
    return ok && running->scheduler.failures == 0; // Closing tasks can fail as well
}

bool run_app(const char *folder, const char *const *arguments, int count) {
    Running running = {};
    return run_to_end(&running, start(&running, folder), (Arguments){ arguments, count });
}

// ---- In two processes. This one can do what the user can, and does it for the other one

static bool open_pipes(Wire *mine, Wire *other) {
    return CreatePipe(&mine->in, &other->out, nullptr, 0) && CreatePipe(&other->in, &mine->out, nullptr, 0);
}

static void close_wire(Wire *wire) {
    if (wire->in != nullptr) {
        CloseHandle(wire->in);
    }
    if (wire->out != nullptr) {
        CloseHandle(wire->out);
    }
    *wire = (Wire){};
}

static bool send_start(const Wire *wire, const Package *package, Arguments arguments) {
    WireWriter body = {};
    package_write(package, &body);
    writer_number(&body, (uint64_t)arguments.count);
    for (int i = 0; i < arguments.count; i++) {
        writer_text(&body, text_of(arguments.texts[i]));
    }
    bool ok = !body.failed && wire_send(wire, (Message){ .kind = MESSAGE_START }, &body);
    writer_free(&body);
    return ok;
}

static bool start_inside(Container *container, const Isolation *isolation, const App *app, Wire *other, Error *error) {
    wchar_t          in[24], out[24];
    const wchar_t   *arguments[] = { L"isolated", in, out, nullptr };
    ContainerOptions options     = { .name           = isolation->container,
                                     .title          = L"Lunette",
                                     .arguments      = arguments,
                                     .handles        = { other->in, other->out },
                                     .has_microphone = app_may(app, "audio.record"),
                                     .is_open        = isolation->is_open };
    swprintf(in, 24, L"%llu", (unsigned long long)(uintptr_t)other->in);
    swprintf(out, 24, L"%llu", (unsigned long long)(uintptr_t)other->out);
    return container_start(container, &options, error);
}

bool run_isolated(const Isolation *isolation, const char *const *arguments, int count) {
    Arena     arena   = {};
    Package   package = {};
    App       app     = {};
    WireTable table;
    Error     error = {};
    Wire      mine = {}, other = {};
    Container container = {};
    DWORD     code      = 1;
    bool      ok        = arena_create(&arena, PACKAGE_RESERVE) &&
                          package_open(&package, &arena, isolation->folder, MODULES, MODULE_COUNT, &error);
    package.data        = isolation->data;
    ok = ok && app_open(&app, &package) && wire_table(&table, &arena, OUTSIDE_MODULES, OUTSIDE_COUNT, &error) &&
         open_pipes(&mine, &other) && start_inside(&container, isolation, &app, &other, &error);
    if (ok) {
        close_wire(&other); // Only the app has them now, so its end is noticed
        app.served = container.id;
        ok         = send_start(&mine, &package, (Arguments){ arguments, count });
        if (ok) {
            broker_serve(&app, &mine, &table);
            close_wire(&mine);
            WaitForSingleObject(container.process, INFINITE);
        }
        ok = GetExitCodeProcess(container.process, &code) && code == 0 && ok;
    } else {
        complain_start(&error);
    }
    container_close(&container);
    close_wire(&mine);
    close_wire(&other);
    if (app.loop != nullptr) {
        app_close(&app);
    }
    arena_destroy(&arena);
    return ok;
}

bool run_inside(const char *in, const char *out) {
    Running   running = {};
    Wire      wire    = { (HANDLE)(uintptr_t)strtoull(in, nullptr, 10), (HANDLE)(uintptr_t)strtoull(out, nullptr, 10) };
    WireTable table;
    Message   message;
    char     *body  = nullptr;
    Error     error = {};
    if (!wire_receive(&wire, &message, &body) || message.kind != MESSAGE_START) {
        fputs("lunette starts this command by itself\n", stderr);
        free(body);
        return false;
    }
    WireReader   reader = { .data = body, .left = message.size };
    Remote      *remote = nullptr;
    const char **texts  = nullptr;
    int          count  = 0;
    bool         ok     = arena_create(&running.arena, PACKAGE_RESERVE) &&
                          package_read(&running.package, &running.arena, &reader, MODULES, MODULE_COUNT, &error) &&
                          wire_table(&table, &running.arena, OUTSIDE_MODULES, OUTSIDE_COUNT, &error);
    if (ok) {
        count = (int)reader_number(&reader);
        texts = arena_push(&running.arena, (size_t)count * sizeof(char *), alignof(char *));
        for (int i = 0; i < count && texts != nullptr; i++) {
            texts[i] = reader_text(&reader).data;
        }
        ok = texts != nullptr && reader_end(&reader) && (remote = remote_open(&wire, &table)) != nullptr &&
             start_app(&running, remote, &error);
    }
    if (!ok) {
        complain_start(&error);
    }
    Arena arena   = running.arena; // The last ones that need it are the broker's descriptions
    running.arena = (Arena){};
    ok            = run_to_end(&running, ok, (Arguments){ texts, count });
    remote_close(remote);
    arena_destroy(&arena);
    free(body);
    return ok;
}

// ---- Checking

// Gives "global a, b, c;" with all that scripts can use. In front of a file, it makes any other name an error of the
// compiler, because Lua 5.5 allows undeclared names only where nothing is declared
static int list_globals(lua_State *L) {
    luaL_Buffer buffer;
    const char *separator = "global ";
    int         count     = 0;
    lua_pushglobaltable(L);
    lua_newtable(L); // The names first, because a buffer needs the top of the stack for itself
    lua_pushnil(L);
    while (lua_next(L, 1) != 0) {
        lua_pop(L, 1);
        lua_pushvalue(L, -1);
        lua_rawseti(L, 2, ++count);
    }
    luaL_buffinit(L, &buffer);
    for (int i = 1; i <= count; i++) {
        luaL_addstring(&buffer, separator);
        lua_rawgeti(L, 2, i);
        luaL_addvalue(&buffer);
        separator = ", ";
    }
    luaL_addstring(&buffer, "; ");
    luaL_pushresult(&buffer);
    return 1;
}

static bool check_source(Running *running, const Source *source, Text globals) {
    lua_State  *L      = host_state(running->host);
    const char *name   = running->package.name;
    int         top    = lua_gettop(L);
    size_t      mark   = running->arena.used;
    size_t      length = globals.length + source->text.length;
    char       *text   = arena_push(&running->arena, length, 1);
    char        chunk[1024];
    snprintf(chunk, sizeof(chunk), "@%s", source->path);
    bool ok = text != nullptr;
    if (!ok) {
        complain(name, "no memory to check it");
    } else if (host_load(L, chunk, source->text.data, source->text.length) != HOST_OK) {
        complain(name, host_error(running->host));
        ok = false;
    } else {
        memcpy(text, globals.data, globals.length);
        memcpy(text + globals.length, source->text.data, source->text.length);
        ok = host_load(L, chunk, text, length) == HOST_OK;
        if (!ok) {
            char message[1024];
            snprintf(message, sizeof(message), "%s (write _G.name if you mean a global variable)",
                     host_error(running->host));
            complain(name, message);
        }
    }
    lua_settop(L, top);
    arena_reset(&running->arena, mark);
    return ok;
}

bool run_check(const char *folder) {
    Running running = {};
    bool    ok      = start(&running, folder);
    if (ok) {
        lua_State *L = host_state(running.host);
        lua_pushcfunction(L, list_globals);
        ok = host_call(L, "listing the globals", 0, 1) == HOST_OK;
        if (ok) {
            Text globals;
            globals.data = lua_tolstring(L, -1, &globals.length); // Stays on the stack
            for (size_t i = 0; i < running.package.source_count; i++) {
                ok = check_source(&running, &running.package.sources[i], globals) && ok;
            }
        } else {
            complain(running.package.name, host_error(running.host));
        }
    }
    if (ok) {
        printf("%s: %zu %s fine\n", running.package.name, running.package.source_count,
               running.package.source_count == 1 ? "file is" : "files are");
    }
    stop(&running);
    return ok;
}
