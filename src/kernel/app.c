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
    loop_destroy(app->loop); // First: other threads may still use the objects
    app->loop = nullptr;
    handles_close_all(&app->handles);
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
