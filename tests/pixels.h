// Reads what a window shows
#ifndef LUNETTE_PIXELS_H
#define LUNETTE_PIXELS_H

#include "window_test.h"

static uint8_t *g_pixels; // Of the newest window, red, green, blue and alpha
static uint32_t g_width, g_height;

// Draws it twice, because what can be read is the frame before the last one. Not by way of Windows, which paints no
// window on a desktop that nobody sees
[[maybe_unused]] static bool read_window(Window *window) {
    RECT client = {};
    GetClientRect(window->handle, &client);
    g_width  = (uint32_t)client.right;
    g_height = (uint32_t)client.bottom;
    free(g_pixels);
    g_pixels = calloc((size_t)g_width * g_height + 1, 4);
    window_update(window);
    if (window->surface == nullptr) {
        window->surface = surface_create(window->ui->renderer, window->handle, g_width, g_height, window->dpi, false);
    }
    return g_pixels != nullptr && window->surface != nullptr && window_draw(window) && window_draw(window) &&
           surface_read(window->surface, g_width, g_height, g_pixels);
}

[[maybe_unused]] static const uint8_t *pixel_at(int x, int y) {
    static const uint8_t NONE[4] = {};
    return x < 0 || y < 0 || x >= (int)g_width || y >= (int)g_height ? NONE
                                                                     : g_pixels + ((size_t)y * g_width + (size_t)x) * 4;
}

#endif
