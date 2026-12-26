#include "kernel/event.h"
#include "kernel/module.h"

#include <assert.h>
#include <stdlib.h>

typedef struct CallbackSlot {
    uint32_t next; // In one of the lists
    bool     is_used;
    bool     is_unwanted; // Released while it was pending
} CallbackSlot;

constexpr uint32_t CALLBACKS_MAX = 1 << 20;

static void push(Events *events, uint32_t *list, Callback callback) {
    events->slots[callback - 1].next = *list;
    *list                            = callback;
}

static Callback pop(Events *events, uint32_t *list) {
    Callback callback = *list;
    if (callback != 0) {
        *list = events->slots[callback - 1].next;
    }
    return callback;
}

Callback events_take(Events *events) {
    if (events->free == 0) {
        uint32_t      capacity = events->capacity > 0 ? events->capacity * 2 : 32;
        CallbackSlot *slots =
            capacity <= CALLBACKS_MAX ? realloc(events->slots, capacity * sizeof(CallbackSlot)) : nullptr;
        if (slots == nullptr) {
            return 0;
        }
        events->slots = slots;
        for (uint32_t i = capacity; i > events->capacity; i--) {
            slots[i - 1] = (CallbackSlot){};
            push(events, &events->free, i);
        }
        events->capacity = capacity;
    }
    Callback callback = pop(events, &events->free);
    push(events, &events->pending, callback);
    events->slots[callback - 1].is_unwanted = false;
    return callback;
}

void events_keep(Events *events) {
    for (Callback callback; (callback = pop(events, &events->pending)) != 0;) {
        CallbackSlot *slot = &events->slots[callback - 1];
        slot->is_used      = !slot->is_unwanted;
        if (slot->is_unwanted) {
            push(events, &events->released, callback);
        }
    }
}

void events_drop(Events *events) {
    for (Callback callback; (callback = pop(events, &events->pending)) != 0;) {
        push(events, &events->released, callback);
    }
}

void callback_release(App *app, Callback callback) {
    Events *events = &app->events;
    if (callback != 0 && events->slots[callback - 1].is_used) {
        events->slots[callback - 1].is_used = false;
        push(events, &events->released, callback);
    } else if (callback != 0) {
        events->slots[callback - 1].is_unwanted = true; // If it is pending. Otherwise this changes nothing
    }
}

Callback events_forget(Events *events) {
    Callback callback = pop(events, &events->released);
    if (callback != 0) {
        push(events, &events->free, callback);
    }
    return callback;
}

static void end_call(const EventCall *call, bool ok) {
    if (call->ended != nullptr) {
        call->ended(call->user, ok);
    }
}

void event_call(App *app, const EventCall *call) {
    assert(call->count >= 0 && call->count <= EVENT_ARGUMENTS_MAX);
    size_t size = sizeof(Event) + ((size_t)call->count * sizeof(Value));
    for (int i = 0; i < call->count; i++) {
        size += call->arguments[i].kind == VALUE_TEXT ? call->arguments[i].text.length : 0;
    }
    char *block = call->callback != 0 ? malloc(size) : nullptr;
    if (block == nullptr) {
        end_call(call, false); // Without memory the script does not hear of it, as with a click that a busy one misses
        return;
    }
    Event *event = (Event *)block;
    Value *copy  = (Value *)(block + sizeof(Event));
    char  *text  = (char *)(copy + call->count);
    *event       = (Event){ .call = *call };
    for (int i = 0; i < call->count; i++) {
        copy[i] = call->arguments[i];
        if (copy[i].kind == VALUE_TEXT && copy[i].text.length > 0) {
            memcpy(text, copy[i].text.data, copy[i].text.length);
            copy[i].text.data = text;
            text += copy[i].text.length;
        }
    }
    event->call.arguments                                                         = copy;
    *(app->events.last != nullptr ? &app->events.last->next : &app->events.first) = event;
    app->events.last                                                              = event;
    loop_interrupt(app->loop);
}

void event_post(App *app, Callback callback, const Value *argument) {
    event_call(app, &(EventCall){ .callback = callback, .arguments = argument, .count = 1 });
}

static Event *take(Events *events) {
    Event *event = events->first;
    if (event != nullptr) {
        events->first = event->next;
        events->last  = events->first != nullptr ? events->last : nullptr;
    }
    return event;
}

bool events_can_call(const Events *events, Callback callback) {
    return events->slots[callback - 1].is_used;
}

Event *events_next(Events *events) {
    for (Event *event; (event = take(events)) != nullptr;) {
        if (events_can_call(events, event->call.callback)) {
            return event;
        }
        end_call(&event->call, false);
        free(event);
    }
    return nullptr;
}

void events_clear(Events *events) {
    for (Event *event; (event = take(events)) != nullptr;) {
        end_call(&event->call, false);
        free(event);
    }
}

void events_destroy(Events *events) {
    events_clear(events);
    free(events->slots);
    *events = (Events){};
}
