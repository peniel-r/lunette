// Gives recorded frames to the GPU, with Direct3D 12 through SDL. gpu_create needs half a second to load the driver,
// unless driver.h has done that.
// For the main thread.
#ifndef LUNETTE_GPU_H
#define LUNETTE_GPU_H

#include "base/error.h"
#include "gpu/draw.h"
#include "gpu/glyphs.h"
#include "gpu/picture.h"

#include <windows.h>

typedef struct GpuWindow GpuWindow;

[[nodiscard]] Gpu *gpu_create(Error *error);
void               gpu_destroy(Gpu *gpu); // Its windows first. Its pictures are lost. nullptr is fine

Glyphs *gpu_glyphs(const Gpu *gpu);

// Shows frames in a child window, which must exist until gpu_window_destroy
[[nodiscard]] GpuWindow *gpu_window_create(Gpu *gpu, App *app, HWND child, Error *error);
void                     gpu_window_destroy(GpuWindow *window); // nullptr is fine

typedef enum {
    SHOWN,
    SHOWN_LATER, // The GPU has not finished the frames before. Try again with the next refresh of the screen
    SHOWN_LOST,  // The device is gone, for example after an update of its driver. Everything has to be created again
} Shown;

Shown gpu_show(GpuWindow *window, const Draw *draw);

// Draws the frame and waits for its pixels, as red, green, blue, alpha. For tests and pictures of the canvas
[[nodiscard]] bool gpu_read(Gpu *gpu, const Draw *draw, uint8_t *pixels);

#endif
