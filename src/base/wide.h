// UTF-16, which the functions of Windows use for text
#ifndef LUNETTE_WIDE_H
#define LUNETTE_WIDE_H

#include "base/arena.h"
#include "base/error.h"
#include "base/text.h"

#include <wchar.h>

typedef struct {
    const wchar_t *data; // Not terminated by a zero
    size_t         length;
} WideText;

// With a zero after it. nullptr if there is no memory, or if the text has a zero in it or is not UTF-8
wchar_t *wide_from(Arena *arena, Text text, Error *error);
// For text that is only shown: what is not UTF-8 becomes U+FFFD. `data` is nullptr if there is no memory
WideText wide_from_any(Arena *arena, Text text);
// With a zero after it. Halves of a character become U+FFFD. `data` is nullptr if there is no memory
Text wide_to_text(Arena *arena, const wchar_t *text, size_t length);

// "%ls" and all else that swprintf knows, in memory of the arena. nullptr if there is none
wchar_t *wide_format(Arena *arena, const wchar_t *format, ...);

#endif
