// A piece of UTF-8 text that someone else owns. Not terminated by a zero.
#ifndef LUNETTE_TEXT_H
#define LUNETTE_TEXT_H

#include <stddef.h>
#include <string.h>

typedef struct {
    const char *data;
    size_t      length;
} Text;

static inline Text text_of(const char *string) {
    return (Text){ string, strlen(string) };
}

static inline bool text_equals(Text text, const char *string) {
    return strlen(string) == text.length && memcmp(text.data, string, text.length) == 0;
}

static inline bool text_same(Text a, Text b) {
    return a.length == b.length && (a.length == 0 || memcmp(a.data, b.data, a.length) == 0);
}

static inline bool text_starts_with(Text text, const char *start) {
    size_t length = strlen(start);
    return text.length >= length && memcmp(text.data, start, length) == 0;
}

static inline Text text_trim(Text text) {
    while (text.length > 0 && text.data[0] == ' ') {
        text.data++;
        text.length--;
    }
    while (text.length > 0 && text.data[text.length - 1] == ' ') {
        text.length--;
    }
    return text;
}

// Takes what comes before the separator, trimmed, and leaves the rest. Without a separator it takes everything
static inline Text text_cut(Text *rest, char separator) {
    const char *found = rest->length > 0 ? memchr(rest->data, separator, rest->length) : nullptr;
    size_t      taken = found != nullptr ? (size_t)(found - rest->data) : rest->length;
    Text        text  = { rest->data, taken };
    taken += found != nullptr;
    *rest = (Text){ rest->data + taken, rest->length - taken };
    return text_trim(text);
}

#endif
