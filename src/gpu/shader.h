// Shaders of apps, which give what is drawn other colors. For the main thread, except shader_check
#ifndef LUNETTE_SHADER_H
#define LUNETTE_SHADER_H

#include "base/error.h"

#include <stddef.h>

typedef struct App    App;
typedef struct Gpu    Gpu;
typedef struct Shader Shader;

constexpr size_t SHADER_SIZE_MAX   = 1 << 20;
constexpr int    SHADER_VALUES_MAX = 16; // Numbers that it gets, as in lunette.hlsli

// Whether a file is a signed pixel shader for Direct3D 12, as dxc.exe makes them
[[nodiscard]] bool shader_check(const void *file, size_t size, Error *error);
// Also checks it. One user: the caller. The graphics driver compiles it here, which takes some milliseconds
[[nodiscard]] Shader *shader_create(Gpu *gpu, App *app, const void *file, size_t size, Error *error);
Shader               *shader_hold(Shader *shader);
void                  shader_release(Shader *shader);       // nullptr is fine
bool                  shader_is_lost(const Shader *shader); // With its device. What it should draw is left out then

#endif
