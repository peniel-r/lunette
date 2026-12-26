#include "bind/scheduler.h"
#include "base/log.h"
#include "bind/bind.h"
#include "modules/modules.h"

#include <lauxlib.h>
#include <stdio.h>

typedef enum {
    TASK_NEW, // Its thread holds the function and the arguments
    TASK_GOING,
    TASK_DONE,    // Its thread holds the results
    TASK_FAILED,  // The error is on top of its thread
    TASK_STOPPED, // `reason` says why there is neither
} TaskState;

struct Task {
    lua_State  *thread; // Kept by the user value of the task
    TaskState   state;
    bool        must_close; // It closed itself, which happens when it waits
    const char *reason;
    Operation  *operation; // It waits for this, or has and did not take the result yet
    Task       *target;    // It waits for this
    TaskList    waiters;
    TaskList   *list; // That it is in
    Task       *previous, *next;
    uint64_t    turn, wait;
    Callback    callback;               // Of the event that it handles. 0: none
    void (*ended)(void *user, bool ok); // nullptr: nobody wants to know
    void *user;
    char  what[96];
};

static const ObjectType TASK = { .name = "Task" };

// ---- Lists

static void leave(Task *task) {
    TaskList *list = task->list;
    if (list == nullptr) {
        return;
    }
    *(task->previous != nullptr ? &task->previous->next : &list->first) = task->next;
    *(task->next != nullptr ? &task->next->previous : &list->last)      = task->previous;
    task->list                                                          = nullptr;
    task->previous = task->next = nullptr;
}

static void enter_list(Task *task, TaskList *list) {
    leave(task);
    *(list->last != nullptr ? &list->last->next : &list->first) = task;
    task->previous                                              = list->last;
    task->list                                                  = list;
    list->last                                                  = task;
}

static void make_ready(Scheduler *scheduler, Task *task) {
    task->turn = scheduler->turn;
    enter_list(task, &scheduler->ready);
}

// ---- Life of a task

static void release_operation(const Scheduler *scheduler, Task *task) {
    if (task->operation != nullptr) {
        loop_release(scheduler->app->loop, task->operation);
        task->operation = nullptr;
    }
}

static void stop_waiting(const Scheduler *scheduler, Task *task) {
    release_operation(scheduler, task);
    task->target = nullptr;
    leave(task);
}

// The registry forgets it, so afterwards it may be gone
static void end_task(Scheduler *scheduler, Task *task, TaskState state) {
    task->state     = state;
    scheduler->main = task == scheduler->main ? nullptr : scheduler->main;
    while (task->waiters.first != nullptr) {
        make_ready(scheduler, task->waiters.first);
    }
    void (*ended)(void *user, bool ok) = task->ended;
    void      *user                    = task->user;
    lua_State *L                       = host_state(scheduler->host);
    lua_pushnil(L);
    lua_rawsetp(L, LUA_REGISTRYINDEX, task); // The key exists, so this needs no memory
    if (ended != nullptr) {
        ended(user, state == TASK_DONE);
    }
}

void scheduler_report(Scheduler *scheduler) {
    scheduler->failures++;
    log_write(scheduler->app->package->name, "error", text_of(host_error(scheduler->host)));
}

// Raises what its __close handlers raise. The stack of L must hold the task, because the registry forgets it here
int scheduler_close_task(lua_State *L, Scheduler *scheduler, Task *task) {
    if (task == scheduler->current) {
        task->must_close = true;
        return 0;
    }
    if (task->state != TASK_NEW && task->state != TASK_GOING) {
        return 0;
    }
    stop_waiting(scheduler, task);
    task->state       = TASK_STOPPED; // The handlers may close it again
    task->reason      = "was closed";
    lua_State *thread = task->thread;
    bool       ok     = host_close_coroutine(L, thread);
    end_task(scheduler, task, TASK_STOPPED);
    if (!ok) {
        lua_xmove(thread, L, 1);
        return lua_error(L);
    }
    return 0;
}

static int close_for_c(lua_State *L) {
    Task *task = lua_touserdata(L, 2);
    lua_rawgetp(L, LUA_REGISTRYINDEX, task);
    return scheduler_close_task(L, lua_touserdata(L, 1), task);
}

// Not from Lua, so with limits of its own
static void close_task(Scheduler *scheduler, Task *task) {
    lua_State *L = host_state(scheduler->host);
    lua_pushcfunction(L, close_for_c);
    lua_pushlightuserdata(L, scheduler);
    lua_pushlightuserdata(L, task);
    if (bind_call(L, scheduler->app, "closing a task", 2, 0) != HOST_OK) {
        scheduler_report(scheduler);
    }
}

static void fail_task(Scheduler *scheduler, Task *task, TaskState state) {
    if (task->waiters.first == nullptr) {
        scheduler_report(scheduler);
    }
    stop_waiting(scheduler, task);
    end_task(scheduler, task, state);
}

static void run_task(Scheduler *scheduler, Task *task) {
    if (task->state == TASK_NEW && task->callback != 0 &&
        !events_can_call(&scheduler->app->events, task->callback)) { // By a task that ran before it in this turn
        close_task(scheduler, task);
        return;
    }
    leave(task);
    bool is_main       = task == scheduler->main;
    int  failures      = scheduler->failures;
    int  arguments     = task->state == TASK_NEW ? lua_gettop(task->thread) - 1 : 0;
    task->state        = TASK_GOING;
    scheduler->current = task;
    HostRest   rest;
    size_t     mark   = scheduler->app->call.used;
    HostStatus status = host_resume(scheduler->host, task->thread, task->what, arguments, &rest);
    arena_reset(&scheduler->app->call, mark);
    scheduler->current = nullptr;

    if (status == HOST_TIMEOUT) {
        task->reason = "took too long";
        fail_task(scheduler, task, TASK_STOPPED);
    } else if (status != HOST_OK) {
        fail_task(scheduler, task, TASK_FAILED);
    } else if (rest == HOST_FINISHED) {
        stop_waiting(scheduler, task); // An error may have kept it from taking a result
        end_task(scheduler, task, TASK_DONE);
    } else if (rest == HOST_YIELDED) {
        host_blame(scheduler->host, task->thread, "coroutine.yield in a task, where nothing resumes it");
        if (task->waiters.first == nullptr) {
            scheduler_report(scheduler);
        }
        close_task(scheduler, task);
    } else if (task->must_close) {
        close_task(scheduler, task);
    }
    scheduler->main_failed = scheduler->main_failed || (is_main && scheduler->failures > failures);
}

// ---- What scripts see

static Task *check_unended(lua_State *L, Task *task) {
    if (task->state == TASK_NEW || task->state == TASK_GOING) {
        return task;
    }
    if (task->state == TASK_STOPPED) {
        luaL_error(L, "%s %s", task->what, task->reason);
    }
    return nullptr;
}

static int push_outcome(lua_State *L, Task *task) {
    lua_State *thread = task->thread;
    int        count  = task->state == TASK_FAILED ? 1 : lua_gettop(thread);
    luaL_checkstack(L, count, "too many results");
    if (!lua_checkstack(thread, 1)) {
        return luaL_error(L, "not enough memory");
    }
    for (int i = 0; i < count; i++) { // Copies, because others may wait for it too
        lua_pushvalue(thread, task->state == TASK_FAILED ? -1 : i + 1);
        lua_xmove(thread, L, 1);
    }
    return task->state == TASK_FAILED ? lua_error(L) : count;
}

static int wait_ended(lua_State *L, int, lua_KContext) {
    Task *task = lua_touserdata(L, 1);
    if (check_unended(L, task) != nullptr) {
        return luaL_error(L, "waiting was interrupted");
    }
    return push_outcome(L, task);
}

static int task_wait(lua_State *L, Scheduler *scheduler) {
    Task *task = lua_touserdata(L, 1), *current = scheduler->current;
    if (check_unended(L, task) == nullptr) {
        return push_outcome(L, task);
    }
    for (const Task *other = task; other != nullptr; other = other->target) {
        if (other == current) {
            return luaL_error(L, task == current ? "a task cannot wait for itself"
                                                 : "these tasks would wait for each other forever");
        }
    }
    stop_waiting(scheduler, current);
    current->target = task;
    enter_list(current, &task->waiters);
    return host_wait(L, 0, wait_ended);
}

static int async_start(lua_State *L, Scheduler *scheduler) {
    if (scheduler->closing) {
        return luaL_error(L, "the app is closing, so it cannot start a task");
    }
    int       count = lua_gettop(L); // The function and its arguments
    lua_Debug info;
    Task     *task = lua_newuserdatauv(L, sizeof(*task), 1);
    *task          = (Task){ .thread = lua_newthread(L) };
    lua_setiuservalue(L, -2, 1);
    lua_rawgetp(L, LUA_REGISTRYINDEX, &TASK);
    lua_setmetatable(L, -2);
    lua_pushvalue(L, 1);
    lua_getinfo(L, ">S", &info);
    if (info.linedefined > 0) {
        snprintf(task->what, sizeof(task->what), "task %s:%d", info.short_src, info.linedefined);
    } else {
        snprintf(task->what, sizeof(task->what), "task %s", info.short_src);
    }
    if (!lua_checkstack(task->thread, count)) {
        return luaL_error(L, "too many arguments");
    }
    lua_pushvalue(L, -1);
    lua_rawsetp(L, LUA_REGISTRYINDEX, task); // The last thing that can raise
    lua_insert(L, 1);
    lua_xmove(L, task->thread, count);
    make_ready(scheduler, task);
    return 1;
}

int scheduler_describe_task(lua_State *L, const Task *task) {
    static const char *const STATES[] = { "new", "going", "done", "failed", "stopped" };
    lua_pushfstring(L, "%s (%s)", task->what, STATES[task->state]);
    return 1;
}

static const Function FUNCTIONS[] = {
    { "start", nullptr, "run: function, ...: any", "Task", nullptr,
      "Runs a function as a task of its own, from the next turn on, with these arguments. It goes on also if nobody "
      "keeps the task. `close()` ends it where it waits." },
    { "Task:wait", nullptr, "", "later any?", nullptr,
      "Gives what its function returned. Raises its error if it failed, or an error if it was closed." },
};
static const Provided          PROVIDED[] = { async_start, task_wait };
static const ObjectType *const TYPES[]    = { &TASK, nullptr };

const Module ASYNC_MODULE = {
    .name           = "async",
    .help           = "Tasks, which take turns. While one waits, others run.",
    .types          = TYPES,
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};

Provided scheduler_function(const Function *function) {
    for (size_t i = 0; i < sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]); i++) {
        if (function == &FUNCTIONS[i]) {
            return PROVIDED[i];
        }
    }
    return nullptr;
}

// ---- Waiting for operations

lua_KContext scheduler_wait(Scheduler *scheduler, Operation *operation) {
    Task *task = scheduler->current;
    stop_waiting(scheduler, task);
    operation->waiter = task;
    task->operation   = operation;
    task->wait        = ++scheduler->waits;
    enter_list(task, &scheduler->waiting);
    return (lua_KContext)task->wait;
}

Operation *scheduler_ended(Scheduler *scheduler, lua_KContext wait) {
    const Task *task = scheduler->current;
    return task != nullptr && task->operation != nullptr && task->operation->is_done && (lua_KContext)task->wait == wait
               ? task->operation
               : nullptr;
}

void scheduler_done(Scheduler *scheduler) {
    release_operation(scheduler, scheduler->current);
}

// ---- Interface

// Within the loop that Windows runs while the user moves a window
static void take_turn(void *user) {
    Scheduler *scheduler = user;
    if (scheduler->current == nullptr && !scheduler->closing) {
        scheduler_turn(scheduler, false);
    }
}

void scheduler_open(Scheduler *scheduler, Host *host, App *app) {
    *scheduler = (Scheduler){ .host = host, .app = app, .turn = 1 };
    loop_set_turn(app->loop, take_turn, scheduler);
}

void scheduler_close(Scheduler *scheduler) {
    scheduler->closing = true;
    // A task that waits for another becomes ready when that one is closed
    for (Task *task; (task = scheduler->ready.first) != nullptr || (task = scheduler->waiting.first) != nullptr;) {
        close_task(scheduler, task);
    }
}

static int start_for_c(lua_State *L) {
    Scheduler *scheduler = lua_touserdata(L, 1);
    lua_remove(L, 1);
    return async_start(L, scheduler);
}

Task *scheduler_start(Scheduler *scheduler, int arguments) {
    lua_State *L = host_state(scheduler->host);
    lua_pushcfunction(L, start_for_c);
    lua_insert(L, -(arguments + 2));
    lua_pushlightuserdata(L, scheduler);
    lua_insert(L, -(arguments + 2));
    return host_call(L, "starting a task", arguments + 2, 0) == HOST_OK ? scheduler->ready.last : nullptr;
}

void scheduler_set_event(Task *task, const EventCall *call) {
    task->callback = call->callback;
    task->ended    = call->ended;
    task->user     = call->user;
}

bool scheduler_turn(Scheduler *scheduler, bool wait) {
    App *app = scheduler->app;
    loop_pump(app->loop);
    for (;;) {
        bool       can_wait  = scheduler->ready.first == nullptr && app->events.first == nullptr &&
                               (scheduler->waiting.first != nullptr || loop_is_held(app->loop));
        Operation *operation = loop_next(app->loop, wait && can_wait);
        if (operation == nullptr) {
            break;
        }
        make_ready(scheduler, operation->waiter);
    }
    bind_start_events(scheduler);
    app->turn = ++scheduler->turn; // Tasks that become ready from here on have to wait for the next turn
    for (Task *task; (task = scheduler->ready.first) != nullptr && task->turn != scheduler->turn;) {
        run_task(scheduler, task);
    }
    return scheduler->ready.first != nullptr || scheduler->waiting.first != nullptr || app->events.first != nullptr ||
           loop_is_held(app->loop);
}
