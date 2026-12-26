#include "base/wide.h"

#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <windows.h>

wchar_t *wide_from(Arena *arena, Text text, Error *error) {
    int length = 0;
    if (text.length > INT_MAX || (text.length > 0 && memchr(text.data, 0, text.length) != nullptr)) {
        error_set(error, "invalid", "read", "a text for Windows must not have a zero in it");
        return nullptr;
    }
    if (text.length > 0) {
        length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data, (int)text.length, nullptr, 0);
        if (length == 0) {
            error_set(error, "invalid", "read", "a text for Windows must be UTF-8");
            return nullptr;
        }
    }
    wchar_t *wide = arena_push(arena, ((size_t)length + 1) * sizeof(wchar_t), alignof(wchar_t));
    if (wide == nullptr) {
        error_set(error, "no_memory", "read", "no memory for a text");
    } else if (length > 0) {
        MultiByteToWideChar(CP_UTF8, 0, text.data, (int)text.length, wide, length);
    }
    return wide;
}

WideText wide_from_any(Arena *arena, Text text) {
    int      bytes  = text.length < INT_MAX ? (int)text.length : 0;
    int      length = bytes > 0 ? MultiByteToWideChar(CP_UTF8, 0, text.data, bytes, nullptr, 0) : 0;
    wchar_t *wide   = arena_push(arena, ((size_t)length + 1) * sizeof(wchar_t), alignof(wchar_t));
    if (wide == nullptr) {
        return (WideText){};
    }
    if (length > 0) {
        MultiByteToWideChar(CP_UTF8, 0, text.data, bytes, wide, length);
    }
    return (WideText){ wide, (size_t)length };
}

Text wide_to_text(Arena *arena, const wchar_t *text, size_t length) {
    int bytes = 0;
    if (length > 0 && length <= INT_MAX) {
        bytes = WideCharToMultiByte(CP_UTF8, 0, text, (int)length, nullptr, 0, nullptr, nullptr);
    }
    char *data = length <= INT_MAX ? arena_push(arena, (size_t)bytes + 1, 1) : nullptr;
    if (data != nullptr && bytes > 0) {
        WideCharToMultiByte(CP_UTF8, 0, text, (int)length, data, bytes, nullptr, nullptr);
    }
    return (Text){ data, data != nullptr ? (size_t)bytes : 0 };
}

wchar_t *wide_format(Arena *arena, const wchar_t *format, ...) {
    va_list arguments, again;
    va_start(arguments, format);
    va_copy(again, arguments);
    int      length = _vscwprintf(format, arguments);
    wchar_t *text = length >= 0 ? arena_push(arena, ((size_t)length + 1) * sizeof(wchar_t), alignof(wchar_t)) : nullptr;
    if (text != nullptr) {
        vswprintf(text, (size_t)length + 1, format, again);
    }
    va_end(again);
    va_end(arguments);
    return text;
}
