// Colors as scripts write them, and as the drawing layers take them: 0xAARRGGBB
#ifndef LUNETTE_COLOR_H
#define LUNETTE_COLOR_H

#include "base/text.h"

#include <stdint.h>

// "#rrggbb" or "#rrggbbaa". False if it is neither
[[nodiscard]] static inline bool color_read(Text text, uint32_t *color) {
    uint32_t value = 0;
    if ((text.length != 7 && text.length != 9) || text.data[0] != '#') {
        return false;
    }
    for (size_t i = 1; i < text.length; i++) {
        char c     = text.data[i];
        int  digit = c >= '0' && c <= '9'   ? c - '0'
                     : c >= 'a' && c <= 'f' ? c - 'a' + 10
                     : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                            : -1;
        if (digit < 0) {
            return false;
        }
        value = value << 4 | (uint32_t)digit;
    }
    *color = text.length == 7 ? 0xFF000000 | value : value >> 8 | value << 24;
    return true;
}

constexpr char COLOR_REASON[] = "a color is like \"#1e90ff\", or \"#1e90ff80\" to let half through";

#endif
