#include "kernel/event.h"
#include "kernel/module.h"

#include <stdlib.h>

typedef struct CallbackSlot {
    uint32_t next; // In one of the lists
    bool     is_used;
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
    return callback;
}

void events_keep(Events *events) {
    for (Callback callback; (callback = pop(events, &events->pending)) != 0;) {
        events->slots[callback - 1].is_used = true;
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
    }
}

Callback events_forget(Events *events) {
    Callback callback = pop(events, &events->released);
    if (callback != 0) {
        push(events, &events->free, callback);
    }
    return callback;
}

void event_post(App *app, Callback callback, const Value *argument) {
    if (callback == 0) {
        return;
    }
    size_t length = argument->kind == VALUE_TEXT ? argument->text.length : 0;
    char  *block  = malloc(sizeof(Event) + sizeof(Value) + length);
    if (block == nullptr) {
        return; // Then the script does not hear of it, as with a click that a busy program misses
    }
    Event *event     = (Event *)block;
    *event           = (Event){ .callback = callback, .argument = (Value *)(block + sizeof(Event)) };
    *event->argument = *argument;
    if (length > 0) {
        char *text = block + sizeof(Event) + sizeof(Value);
        memcpy(text, argument->text.data, length);
        event->argument->text.data = text;
    }
    *(app->events.last != nullptr ? &app->events.last->next : &app->events.first) = event;
    app->events.last                                                              = event;
    loop_interrupt(app->loop);
}

Event *events_next(Events *events) {
    for (Event *event; (event = events->first) != nullptr;) {
        events->first = event->next;
        events->last  = events->first != nullptr ? events->last : nullptr;
        if (events->slots[event->callback - 1].is_used) {
            return event;
        }
        free(event);
    }
    return nullptr;
}

void events_destroy(Events *events) {
    for (Event *event; (event = events->first) != nullptr;) {
        events->first = event->next;
        free(event);
    }
    free(events->slots);
    *events = (Events){};
}
