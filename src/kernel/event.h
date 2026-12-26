// Functions of a script that a module calls later, such as `on_change` of a slider. A module never calls Lua: it posts
// an event, and `bind` starts a task with the function in the next turn. Only for the main thread.
#ifndef LUNETTE_EVENT_H
#define LUNETTE_EVENT_H

#include <stddef.h>
#include <stdint.h>

typedef uint32_t          Callback; // 0: none
typedef struct App        App;
typedef struct Value      Value;
typedef struct ObjectType ObjectType;

constexpr int EVENT_ARGUMENTS_MAX = 6;

typedef struct {
    struct CallbackSlot *slots; // The place of a callback is its number minus one
    uint32_t             capacity;
    uint32_t             free, pending, released; // Lists, as numbers of callbacks
    struct Event        *first, *last;
} Events;

// ---- For modules. A module owns the callbacks in the arguments of a function that did not fail

void callback_release(App *app, Callback callback); // 0 is fine. Events that wait are dropped

typedef struct {
    Callback          callback;
    const Value      *arguments; // Boolean, integer, number, text, which is copied, or an object as a handle
    int               count;
    const ObjectType *type; // Of the objects among them
    // Exactly once, on the main thread, also if nothing ran: then maybe before event_call returns. `ok`: the function
    // ended without an error. Must not call Lua. nullptr: nobody wants to know
    void (*ended)(void *user, bool ok);
    void *user;
} EventCall;

void event_call(App *app, const EventCall *call);
// With one argument, which is nil for VALUE_NONE. Without a callback nothing happens
void event_post(App *app, Callback callback, const Value *argument);

// ---- For `bind`, which keeps the functions by their numbers

typedef struct Event {
    struct Event *next;
    EventCall     call; // The arguments follow in the same block, and then their texts
} Event;

// A new number, which is pending until events_keep. 0 without memory
Callback events_take(Events *events);
void     events_keep(Events *events); // The module has all that are pending
void     events_drop(Events *events); // Nobody has: they are released
// The next event, which the caller frees and ends. Those whose callback was released are left out, and end here
Event *events_next(Events *events);
bool   events_can_call(const Events *events, Callback callback); // False: it was released
// The next number whose function can be forgotten, and that is free afterwards. 0: none
Callback events_forget(Events *events);
void     events_clear(Events *events); // Ends those that wait. The objects of the app must still be there
void     events_destroy(Events *events);

#endif
