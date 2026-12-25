// What an app waits for: work on other threads, and time. Everything here belongs to the main thread, except `work`.
#ifndef LUNETTE_LOOP_H
#define LUNETTE_LOOP_H

#include <stdint.h>

enum CallStatus : int;
typedef struct Loop      Loop;
typedef struct Operation Operation;
typedef struct Call      Call;
typedef enum CallStatus  CallStatus; // In module.h

// The first member of a struct of the module, with what `work` needs and what it finds out
struct Operation {
    // Set by the module
    void (*work)(Operation *operation);                     // On another thread. Must end by itself or after `cancel`
    CallStatus (*finish)(Operation *operation, Call *call); // Then on the main thread: gives the result. May be nullptr
    void (*cancel)(Operation *operation);  // Nobody waits any more, `work` should end soon. It may have ended already.
                                           // May be nullptr
    void (*destroy)(Operation *operation); // Always the last one, after `work` has returned

    // Set by the loop and by whoever waits
    void      *waiter;
    Loop      *loop;
    Operation *next;
    uint64_t   due, order; // Of timers
    uint32_t   place;      // In the heap of timers
    bool       is_timer, is_done, is_cancelled;
};

Loop *loop_create(void); // nullptr if something is missing
// Cancels all, and waits until every `work` has returned. nullptr is fine
void loop_destroy(Loop *loop);

// Runs `work`. False if Windows cannot, and then the caller still owns the operation
[[nodiscard]] bool loop_start(Loop *loop, Operation *operation);
// Ends after this time. `seconds` must be a duration. nullptr without memory
Operation *loop_sleep(Loop *loop, double seconds);
bool       loop_is_duration(double seconds); // From 0 to about 30 years

// The next operation that has ended. The caller now owns it. nullptr: none has yet, or with `wait`, none ever will, or
// loop_interrupt was called
Operation *loop_next(Loop *loop, bool wait);
// ---- Windows. As long as there are holds, more can happen, so loop_next waits with nothing else to wait for

void loop_hold(Loop *loop, int change); // 1 or -1. A loop of nullptr is fine, for what ends after it
// `pump` handles the messages of Windows. It is called while the loop waits, and by loop_pump
void loop_set_pump(Loop *loop, void (*pump)(void));
void loop_pump(Loop *loop);
bool loop_is_held(const Loop *loop);
// Something else than an operation has happened: loop_next returns nullptr at once, also the next time it is called
void loop_interrupt(Loop *loop);
// While the user moves a window or a menu is open, Windows runs a loop of its own inside of `pump`. There a timer calls
// this, so that tasks go on
void loop_set_turn(Loop *loop, void (*turn)(void *user), void *user);
void loop_turn(Loop *loop);

// For whoever waited and no longer does, also if the operation has ended. Destroys it, now or later
void loop_release(Loop *loop, Operation *operation);

#endif
