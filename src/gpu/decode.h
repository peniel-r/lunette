// PNG and JPEG files as pixels, with the codecs of Windows. For any thread that may wait
#ifndef LUNETTE_DECODE_H
#define LUNETTE_DECODE_H

#include "base/error.h"

#include <stddef.h>
#include <stdint.h>

typedef struct App App;

constexpr uint32_t PICTURE_MAX = 16'384; // On each side, as for textures of Direct3D

typedef struct {
    uint32_t width, height;
    uint8_t *data; // Red, green, blue and alpha, which is in the colors already. Counts for the app
} Pixels;

// The size is checked before there is memory for it, because a small file can ask for a lot
[[nodiscard]] bool pixels_decode(App *app, const void *file, size_t size, Pixels *pixels, Error *error);
void               pixels_free(App *app, Pixels *pixels);

#endif
