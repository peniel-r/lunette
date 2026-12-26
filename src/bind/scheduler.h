// Tasks: coroutines that take turns on the main thread. One that waits lets the others run. Every turn of a task has
// limits of its own, so a slow one does not stop the rest.
#ifndef LUNETTE_SCHEDULER_H
#define LUNETTE_SCHEDULER_H

#include "bind/host.h"
#include "kernel/module.h"

typedef struct Task Task; // Lives in Lua. The registry keeps it until it has ended

typedef struct {
    Task *first, *last;
} TaskList;

typedef struct {
    Host    *host;
    App     *app;
    TaskList ready;   // Each task that has not ended is in one of these, or waits for another task, or is `current`
    TaskList waiting; // For an operation of the loop
    Task    *current;
    uint64_t turn, waits;
    int      failures; // Tasks that failed while no other task waited for them. The log has their errors
    Task    *main;     // Set by whoever started it, and nullptr once it has ended
    bool     main_failed, closing;
    bool     keeps_functions;       // Those in the arguments that are read are for a module, which calls them later
    bool     has_stopped_collector; // While they are kept
} Scheduler;

// Must stay where it is. The host and the app must outlive it
void scheduler_open(Scheduler *scheduler, Host *host, App *app);
// Closes all tasks, which runs their __close handlers. Not from within a task
void scheduler_close(Scheduler *scheduler);

// The function on the stack of host_state, with this many arguments above it, becomes a task. It runs in the next turn.
// nullptr if there is no memory for it. The task is valid until it has ended
[[nodiscard]] Task *scheduler_start(Scheduler *scheduler, int arguments);
// The task runs the function of this event. It does not begin if the function is released before, and `ended` of the
// event is called once, when the task has ended
void scheduler_set_event(Task *task, const EventCall *call);
// Runs every task that can go on once. With `wait`, waits until there is one, or an event. False when no task and no
// window is left
bool scheduler_turn(Scheduler *scheduler, bool wait);

// ---- For bind.c

void scheduler_report(Scheduler *scheduler); // Counts and logs what host_error says

typedef int (*Provided)(lua_State *L, Scheduler *scheduler);

Provided scheduler_function(const Function *function); // For those of ASYNC_MODULE, otherwise nullptr
// The current task will wait for this. The result is for scheduler_ended
lua_KContext scheduler_wait(Scheduler *scheduler, Operation *operation);
// What the current task has waited for, valid until scheduler_done or the end of its turn. nullptr: something else
Operation *scheduler_ended(Scheduler *scheduler, lua_KContext wait);
void       scheduler_done(Scheduler *scheduler);
int        scheduler_close_task(lua_State *L, Scheduler *scheduler, Task *task);
int        scheduler_describe_task(lua_State *L, const Task *task);

#endif
