#include "kernel/loop.h"

#include <stdlib.h>
#include <windows.h>

constexpr uint64_t TICKS_PER_SECOND = 10'000'000, TICKS_PER_MS = 10'000;

struct Loop {
    Operation **timers; // A heap: the first is due first
    uint32_t    timer_count, timer_capacity;
    uint32_t    working; // Started and not yet given out by loop_next
    uint64_t    order;
    int         holds;
    bool        is_interrupted, is_pumping;
    void (*pump)(void);
    void (*turn)(void *user);
    void *turn_user;

    PTP_CLEANUP_GROUP   group;
    TP_CALLBACK_ENVIRON environment;

    // Shared with the workers
    HANDLE     wake;
    SRWLOCK    lock;
    Operation *first, *last; // Have ended
};

static uint64_t now(void) {
    ULONGLONG ticks;
    QueryUnbiasedInterruptTime(&ticks); // Stands still while the PC sleeps, as the timeouts of Windows do
    return ticks;
}

// ---- Timers

static bool is_before(const Operation *a, const Operation *b) {
    return a->due < b->due || (a->due == b->due && a->order < b->order);
}

static void put(Loop *loop, uint32_t place, Operation *timer) {
    loop->timers[place] = timer;
    timer->place        = place;
}

// Finds the right place for a timer, starting at a free one
static void settle(Loop *loop, uint32_t place, Operation *timer) {
    while (place > 0 && is_before(timer, loop->timers[(place - 1) / 2])) {
        put(loop, place, loop->timers[(place - 1) / 2]);
        place = (place - 1) / 2;
    }
    for (;;) {
        uint32_t child = place * 2 + 1;
        if (child + 1 < loop->timer_count && is_before(loop->timers[child + 1], loop->timers[child])) {
            child++;
        }
        if (child >= loop->timer_count || !is_before(loop->timers[child], timer)) {
            break;
        }
        put(loop, place, loop->timers[child]);
        place = child;
    }
    put(loop, place, timer);
}

static void remove_timer(Loop *loop, Operation *timer) {
    Operation *last = loop->timers[--loop->timer_count];
    if (last != timer) {
        settle(loop, timer->place, last);
    }
}

static void destroy_timer(Operation *operation) {
    free(operation);
}

bool loop_is_duration(double seconds) {
    return seconds >= 0 && seconds <= 1e9; // False for NaN
}

Operation *loop_sleep(Loop *loop, double seconds) {
    if (loop->timer_count == loop->timer_capacity) {
        uint32_t    capacity = loop->timer_capacity > 0 ? loop->timer_capacity * 2 : 32;
        Operation **timers   = realloc(loop->timers, capacity * sizeof(*timers));
        if (timers == nullptr) {
            return nullptr;
        }
        loop->timers         = timers;
        loop->timer_capacity = capacity;
    }
    Operation *timer = calloc(1, sizeof(*timer));
    if (timer != nullptr) {
        *timer = (Operation){ .destroy  = destroy_timer,
                              .is_timer = true,
                              .due      = now() + (uint64_t)(seconds * (double)TICKS_PER_SECOND),
                              .order    = loop->order++ };
        settle(loop, loop->timer_count++, timer);
    }
    return timer;
}

// ---- Work

static void CALLBACK run_work(PTP_CALLBACK_INSTANCE instance, void *user) {
    Operation *operation = user;
    Loop      *loop      = operation->loop;
    CallbackMayRunLong(instance);
    operation->work(operation);
    AcquireSRWLockExclusive(&loop->lock);
    if (loop->last != nullptr) {
        loop->last->next = operation;
    } else {
        loop->first = operation;
    }
    loop->last = operation;
    ReleaseSRWLockExclusive(&loop->lock);
    SetEvent(loop->wake); // The loop still exists: loop_destroy waits for this function
}

bool loop_start(Loop *loop, Operation *operation) {
    operation->loop = loop;
    if (!TrySubmitThreadpoolCallback(run_work, operation, &loop->environment)) {
        return false;
    }
    loop->working++;
    return true;
}

static Operation *take_ended(Loop *loop) {
    AcquireSRWLockExclusive(&loop->lock);
    Operation *operation = loop->first;
    if (operation != nullptr) {
        loop->first = operation->next;
        loop->last  = loop->first != nullptr ? loop->last : nullptr;
    }
    ReleaseSRWLockExclusive(&loop->lock);
    if (operation != nullptr) {
        operation->next = nullptr;
        loop->working--;
    }
    return operation;
}

Operation *loop_next(Loop *loop, bool wait) {
    for (;;) {
        Operation *operation = take_ended(loop);
        DWORD      timeout   = INFINITE;
        if (operation != nullptr && operation->is_cancelled) {
            operation->destroy(operation);
            continue;
        }
        if (operation == nullptr && loop->timer_count > 0) {
            uint64_t time = now(), due = loop->timers[0]->due;
            if (due <= time) {
                operation = loop->timers[0];
                remove_timer(loop, operation);
            } else {
                uint64_t ms = (due - time + TICKS_PER_MS - 1) / TICKS_PER_MS;
                timeout     = ms < INFINITE ? (DWORD)ms : INFINITE - 1;
            }
        }
        if (operation != nullptr) {
            operation->is_done = true;
            return operation;
        }
        if (!wait || loop->is_interrupted || (loop->working == 0 && loop->timer_count == 0 && loop->holds <= 0)) {
            loop->is_interrupted = false;
            return nullptr;
        }
        if (loop->pump == nullptr) {
            WaitForSingleObject(loop->wake, timeout);
        } else if (MsgWaitForMultipleObjectsEx(1, &loop->wake, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE) ==
                   WAIT_OBJECT_0 + 1) {
            loop_pump(loop);
        }
    }
}

// ---- Windows

void loop_hold(Loop *loop, int change) {
    if (loop != nullptr) {
        loop->holds += change;
        loop->is_interrupted = true; // Perhaps there is nothing to wait for any more
    }
}

bool loop_is_held(const Loop *loop) {
    return loop->holds > 0;
}

void loop_set_pump(Loop *loop, void (*pump)(void)) {
    loop->pump = pump;
}

void loop_pump(Loop *loop) {
    if (loop->pump != nullptr && !loop->is_pumping) {
        loop->is_pumping = true;
        loop->pump();
        loop->is_pumping = false;
    }
}

void loop_interrupt(Loop *loop) {
    if (loop != nullptr) {
        loop->is_interrupted = true;
    }
}

void loop_set_turn(Loop *loop, void (*turn)(void *user), void *user) {
    if (loop != nullptr) {
        loop->turn      = turn;
        loop->turn_user = user;
    }
}

void loop_turn(Loop *loop) {
    if (loop != nullptr && loop->is_pumping && loop->turn != nullptr) {
        loop->turn(loop->turn_user);
        loop->is_interrupted = true; // The turn around this one waits for what may have happened already
    }
}

void loop_release(Loop *loop, Operation *operation) {
    if (operation->is_done) {
        operation->destroy(operation);
    } else if (operation->is_timer) {
        remove_timer(loop, operation);
        operation->destroy(operation);
    } else {
        operation->is_cancelled = true; // loop_next destroys it
        if (operation->cancel != nullptr) {
            operation->cancel(operation);
        }
    }
}

// ---- Loop

Loop *loop_create(void) {
    Loop *loop = calloc(1, sizeof(*loop));
    if (loop == nullptr) {
        return nullptr;
    }
    InitializeThreadpoolEnvironment(&loop->environment);
    InitializeSRWLock(&loop->lock);
    loop->wake  = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    loop->group = CreateThreadpoolCleanupGroup();
    if (loop->wake == nullptr || loop->group == nullptr) {
        loop_destroy(loop);
        return nullptr;
    }
    SetThreadpoolCallbackCleanupGroup(&loop->environment, loop->group, nullptr);
    return loop;
}

void loop_destroy(Loop *loop) {
    if (loop == nullptr) {
        return;
    }
    while (loop->timer_count > 0) {
        loop_release(loop, loop->timers[0]);
    }
    loop->turn  = nullptr;
    loop->holds = 0;
    while (loop->working > 0) { // Messages are still handled: a dialog on another thread needs its window for its end
        Operation *operation = loop_next(loop, true);
        if (operation != nullptr) {
            operation->destroy(operation);
        }
    }
    if (loop->group != nullptr) {
        CloseThreadpoolCleanupGroupMembers(loop->group, FALSE, nullptr); // Until run_work has returned
        CloseThreadpoolCleanupGroup(loop->group);
    }
    DestroyThreadpoolEnvironment(&loop->environment);
    if (loop->wake != nullptr) {
        CloseHandle(loop->wake);
    }
    free(loop->timers);
    free(loop);
}
