#include "kernel/app.h"

#include <stdlib.h>
#include <string.h>

constexpr size_t CALL_RESERVE  = 64 << 20;
constexpr size_t OBJECT_MEMORY = 512 << 20;

bool app_open(App *app, const char *name, const char *const *capabilities, size_t capability_count) {
    *app = (App){
        .name = name, .capabilities = capabilities, .capability_count = capability_count, .memory_max = OBJECT_MEMORY
    };
    app->loop = loop_create();
    return app->loop != nullptr && arena_create(&app->call, CALL_RESERVE);
}

void app_close(App *app) {
    loop_destroy(app->loop); // First: other threads may still use the objects
    app->loop = nullptr;
    handles_close_all(&app->handles);
    arena_destroy(&app->call);
}

bool app_may(const App *app, const char *capability) {
    bool may = capability == nullptr;
    for (size_t i = 0; i < app->capability_count && !may; i++) {
        may = strcmp(app->capabilities[i], capability) == 0;
    }
    return may;
}

void *app_allocate(App *app, size_t size) {
    if (size > app->memory_max - app->memory) {
        return nullptr;
    }
    void *block = calloc(1, size > 0 ? size : 1);
    app->memory += block != nullptr ? size : 0;
    return block;
}

void app_free(App *app, void *block, size_t size) {
    if (block != nullptr) {
        app->memory -= size;
        free(block);
    }
}
