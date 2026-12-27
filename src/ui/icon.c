// Drawings that an app has loaded. Only their text is kept: what is drawn belongs to the controls that show it
#include "ui/ui.h"

#include <string.h>

struct Icon {
    App   *app;
    int    users; // The script, and each control that has it
    char  *svg;
    size_t length;
};

Icon *icon_create(App *app, const char *svg, size_t length) {
    Icon *icon = app_allocate(app, sizeof(*icon));
    if (icon == nullptr) {
        return nullptr;
    }
    *icon = (Icon){ .app = app, .users = 1, .svg = app_allocate(app, length), .length = length };
    if (icon->svg == nullptr) {
        icon->length = 0;
        icon_release(icon);
        return nullptr;
    }
    memcpy(icon->svg, svg, length);
    return icon;
}

void icon_hold(Icon *icon) {
    icon->users++;
}

void icon_release(Icon *icon) {
    if (icon != nullptr && --icon->users == 0) {
        app_free(icon->app, icon->svg, icon->length);
        app_free(icon->app, icon, sizeof(*icon));
    }
}

// Direct2D has no way to say what `currentColor` is. A color is shorter, and spaces after it do no harm
static void replace_color(char *text, size_t length, uint32_t color) {
    static const char WORD[] = "currentcolor", DIGITS[] = "0123456789abcdef";
    constexpr size_t  SIZE = sizeof(WORD) - 1;
    for (size_t i = 0; i + SIZE <= length; i++) {
        if (_strnicmp(text + i, WORD, SIZE) == 0) {
            memset(text + i, ' ', SIZE);
            text[i] = '#';
            for (size_t digit = 0; digit < 6; digit++) {
                text[i + 1 + digit] = DIGITS[color >> (20 - 4 * digit) & 15];
            }
            i += SIZE - 1;
        }
    }
}

Image *icon_draw(const Icon *icon, Renderer *renderer, uint32_t color, int size_px) {
    char *svg = size_px > 0 ? malloc(icon->length + 1) : nullptr;
    if (svg == nullptr) {
        return nullptr;
    }
    memcpy(svg, icon->svg, icon->length);
    replace_color(svg, icon->length, color);
    Image *image = image_create_svg(renderer, svg, icon->length, (uint32_t)size_px, (uint32_t)size_px);
    free(svg);
    return image;
}
