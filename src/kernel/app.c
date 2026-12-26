#include "kernel/app.h"

#include <stdlib.h>
#include <string.h>

constexpr size_t CALL_RESERVE  = 64 << 20;
constexpr size_t KEPT_RESERVE  = 1 << 20;
constexpr size_t OBJECT_MEMORY = 512 << 20;

bool app_open(App *app, const Package *package) {
    *app      = (App){ .package = package, .memory_max = OBJECT_MEMORY };
    app->loop = loop_create();
    return app->loop != nullptr && arena_create(&app->call, CALL_RESERVE) && arena_create(&app->kept, KEPT_RESERVE);
}

void app_close(App *app) {
    events_clear(&app->events); // Their ends may need the objects
    loop_destroy(app->loop);    // First: other threads may still use the objects
    app->loop = nullptr;
    handles_close_all(&app->handles);
    for (int i = 0; i < STATES_MAX && app->states[i].type != nullptr; i++) {
        app->states[i].type->destroy(app->states[i].state);
        free(app->states[i].state);
        app->states[i].type = nullptr;
    }
    events_destroy(&app->events);
    arena_destroy(&app->call);
    arena_destroy(&app->kept);
}

const Grant *app_grant(const App *app, const char *capability) {
    for (size_t i = 0; i < app->package->grant_count; i++) {
        if (strcmp(app->package->grants[i].capability, capability) == 0) {
            return &app->package->grants[i];
        }
    }
    return nullptr;
}

bool app_may(const App *app, const char *capability) {
    return capability == nullptr || app_grant(app, capability) != nullptr;
}

void *app_state(App *app, const StateType *type) {
    int i = 0;
    while (i < STATES_MAX && app->states[i].type != nullptr && app->states[i].type != type) {
        i++;
    }
    if (i == STATES_MAX) {
        return nullptr;
    }
    if (app->states[i].type == nullptr) {
        app->states[i].state = calloc(1, type->size);
        app->states[i].type  = app->states[i].state != nullptr ? type : nullptr;
    }
    return app->states[i].state;
}

bool app_count(App *app, size_t size) {
    size_t used = app->memory;
    do {
        if (size > app->memory_max - used) {
            return false;
        }
    } while (!atomic_compare_exchange_weak(&app->memory, &used, used + size));
    return true;
}

void app_uncount(App *app, size_t size) {
    app->memory -= size;
}

void *app_allocate(App *app, size_t size) {
    if (!app_count(app, size)) {
        return nullptr;
    }
    void *block = calloc(1, size > 0 ? size : 1);
    if (block == nullptr) {
        app_uncount(app, size);
    }
    return block;
}

void app_free(App *app, void *block, size_t size) {
    if (block != nullptr) {
        app_uncount(app, size);
        free(block);
    }
}
