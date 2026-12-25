#include "bind/json.h"
#include "bind/bind.h"
#include "modules/modules.h"

#include <lauxlib.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

constexpr int DEPTH_MAX = 64;

// ---- Reading. `rest` is what has not been read yet, and every function moves it forward. Each value that was read is
// on top of the stack; after a mistake the stack may hold more

typedef struct {
    lua_State  *L;
    Text        rest;
    const char *mistake;
} Reader;

static bool wrong(Reader *reader, const char *mistake) {
    reader->mistake = reader->mistake != nullptr ? reader->mistake : mistake;
    return false;
}

static char peek(const Reader *reader) {
    return reader->rest.length > 0 ? reader->rest.data[0] : 0;
}

static void skip(Reader *reader, size_t count) {
    reader->rest = (Text){ reader->rest.data + count, reader->rest.length - count };
}

static bool take(Reader *reader, char c) {
    bool found = reader->rest.length > 0 && reader->rest.data[0] == c;
    skip(reader, found);
    return found;
}

static void skip_space(Reader *reader) {
    while (take(reader, ' ') || take(reader, '\n') || take(reader, '\r') || take(reader, '\t')) {}
}

static bool take_word(Reader *reader, const char *word) {
    if (!text_starts_with(reader->rest, word)) {
        return wrong(reader, "a value was expected");
    }
    skip(reader, strlen(word));
    return true;
}

static bool skip_digits(Reader *reader) {
    size_t before = reader->rest.length;
    while (peek(reader) >= '0' && peek(reader) <= '9') {
        skip(reader, 1);
    }
    return reader->rest.length < before;
}

static bool read_number(Reader *reader) {
    Text start = reader->rest;
    take(reader, '-');
    bool ok = take(reader, '0') || skip_digits(reader);
    if (ok && take(reader, '.')) {
        ok = skip_digits(reader);
    }
    if (ok && (take(reader, 'e') || take(reader, 'E'))) {
        if (!take(reader, '+')) {
            take(reader, '-');
        }
        ok = skip_digits(reader);
    }
    if (!ok) {
        return wrong(reader, "a value was expected");
    }
    lua_State  *L    = reader->L;
    const char *text = lua_pushlstring(L, start.data, start.length - reader->rest.length); // Lua needs its end
    if (lua_stringtonumber(L, text) == 0) {
        return wrong(reader, "this number is too long");
    }
    lua_remove(L, -2);
    return true;
}

static bool read_hex(Reader *reader, uint32_t *code) {
    *code = 0;
    for (int i = 0; i < 4; i++) {
        char c     = peek(reader);
        int  digit = c >= '0' && c <= '9'   ? c - '0'
                     : c >= 'a' && c <= 'f' ? c - 'a' + 10
                     : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                            : -1;
        if (digit < 0) {
            return wrong(reader, "\\u needs four hexadecimal digits");
        }
        *code = *code * 16 + (uint32_t)digit;
        skip(reader, 1);
    }
    return true;
}

static bool read_unicode(Reader *reader, luaL_Buffer *buffer) {
    constexpr uint32_t REPLACEMENT = 0xFFFD;
    uint32_t           code, low;
    if (!read_hex(reader, &code)) {
        return false;
    }
    if (code >= 0xD800 && code <= 0xDFFF) { // Characters above U+FFFF are written as two halves
        Reader after = *reader;
        if (code < 0xDC00 && take(&after, '\\') && take(&after, 'u') && read_hex(&after, &low) && low >= 0xDC00 &&
            low <= 0xDFFF) {
            code         = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
            reader->rest = after.rest;
        } else {
            code = REPLACEMENT;
        }
    }
    char   bytes[4];
    size_t count = code < 0x80 ? 1 : code < 0x800 ? 2 : code < 0x10000 ? 3 : 4;
    for (size_t i = count - 1; i > 0; i--) {
        bytes[i] = (char)(0x80 | (code & 0x3F));
        code >>= 6;
    }
    static const unsigned char LEAD[] = { 0, 0, 0xC0, 0xE0, 0xF0 };
    bytes[0]                          = (char)(LEAD[count] | code);
    luaL_addlstring(buffer, bytes, count);
    return true;
}

static bool read_escape(Reader *reader, luaL_Buffer *buffer) {
    static const char NAMES[] = "\"\\/bfnrt", MEANINGS[] = "\"\\/\b\f\n\r\t";
    char              c     = peek(reader);
    const char       *found = c != 0 ? strchr(NAMES, c) : nullptr;
    if (c != 'u' && found == nullptr) {
        return wrong(reader, "there is no such escape");
    }
    skip(reader, 1);
    if (c == 'u') {
        return read_unicode(reader, buffer);
    }
    luaL_addchar(buffer, MEANINGS[found - NAMES]);
    return true;
}

// Up to a quote, an escape, or what must not be in a text
static Text take_plain(Reader *reader) {
    Text start = reader->rest;
    while (reader->rest.length > 0 && (unsigned char)peek(reader) >= 0x20 && peek(reader) != '"' &&
           peek(reader) != '\\') {
        skip(reader, 1);
    }
    return (Text){ start.data, start.length - reader->rest.length };
}

static bool read_text(Reader *reader) {
    if (!take(reader, '"')) {
        return wrong(reader, "a text was expected");
    }
    Text plain = take_plain(reader);
    if (take(reader, '"')) { // Most texts have no escapes
        lua_pushlstring(reader->L, plain.data, plain.length);
        return true;
    }
    luaL_Buffer buffer;
    luaL_buffinit(reader->L, &buffer);
    luaL_addlstring(&buffer, plain.data, plain.length);
    while (take(reader, '\\')) {
        if (!read_escape(reader, &buffer)) {
            return false;
        }
        plain = take_plain(reader);
        luaL_addlstring(&buffer, plain.data, plain.length);
    }
    luaL_pushresult(&buffer);
    return take(reader, '"') || wrong(reader, "this text has no end, or a line break in it");
}

static bool read_any(Reader *reader, int depth);

static bool read_table(Reader *reader, char close, int depth) {
    lua_State *L = reader->L;
    if (depth >= DEPTH_MAX) {
        return wrong(reader, "there are too many values in each other");
    }
    luaL_checkstack(L, 8, "too many values in each other");
    lua_newtable(L);
    skip(reader, 1);
    skip_space(reader);
    if (take(reader, close)) {
        return true;
    }
    lua_Integer index = 0;
    do {
        skip_space(reader);
        if (close == '}') {
            if (!read_text(reader)) {
                return false;
            }
            skip_space(reader);
            if (!take(reader, ':')) {
                return wrong(reader, "':' was expected");
            }
            skip_space(reader);
        }
        if (!read_any(reader, depth + 1)) {
            return false;
        }
        if (close == '}') {
            lua_rawset(L, -3);
        } else {
            lua_rawseti(L, -2, ++index);
        }
        skip_space(reader);
    } while (take(reader, ','));
    return take(reader, close) || wrong(reader, close == '}' ? "',' or '}' was expected" : "',' or ']' was expected");
}

static bool read_any(Reader *reader, int depth) {
    char c = peek(reader);
    switch (c) {
        case '{':
            return read_table(reader, '}', depth);
        case '[':
            return read_table(reader, ']', depth);
        case '"':
            return read_text(reader);
        case 't':
        case 'f':
            lua_pushboolean(reader->L, c == 't');
            return take_word(reader, c == 't' ? "true" : "false");
        case 'n':
            lua_pushnil(reader->L);
            return take_word(reader, "null");
        default:
            return read_number(reader);
    }
}

static int json_parse(lua_State *L, Scheduler *) {
    Text text;
    text.data     = lua_tolstring(L, 1, &text.length);
    Reader reader = { .L = L, .rest = text };
    skip_space(&reader);
    bool ok = read_any(&reader, 0);
    skip_space(&reader);
    if (ok && (reader.rest.length == 0 || wrong(&reader, "something follows after the value"))) {
        return 1;
    }
    int line = 1;
    for (const char *c = text.data; c < reader.rest.data; c++) {
        line += *c == '\n';
    }
    Error error;
    error_set(&error, "invalid", "parse", "(line %d) %s", line, reader.mistake);
    lua_pushnil(L);
    bind_push_error(L, &error);
    return 2;
}

// ---- Writing, into the arena of the call. The collector stands still meanwhile: finalizers of the script could change
// the tables. That is why mistakes are raised here and not with luaL_error

typedef struct {
    lua_State *L;
    Arena     *arena;
    char      *data;
    size_t     length, cap;
} Writer;

[[gnu::format(printf, 2, 3)]] static void refuse(const Writer *writer, const char *format, ...) {
    char    message[100];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(message, sizeof(message), format, arguments);
    va_end(arguments);
    lua_gc(writer->L, LUA_GCRESTART);
    luaL_error(writer->L, "%s", message);
}

static void put(Writer *writer, const char *text, size_t length) {
    constexpr size_t STEP = 4096;
    while (length > writer->cap - writer->length) {
        // The next block follows right after the last one. AddressSanitizer keeps them apart, so there it is copied
        size_t size  = writer->cap > STEP ? writer->cap : STEP;
        char  *block = arena_push(writer->arena, size, 1);
        if (block != nullptr && block != writer->data + writer->cap) {
            block = arena_push(writer->arena, writer->cap + size, 1);
            if (block != nullptr && writer->length > 0) {
                memcpy(block, writer->data, writer->length);
            }
            writer->data = block;
        }
        if (block == nullptr) {
            refuse(writer, "not enough memory for the text");
        }
        writer->cap += size;
    }
    memcpy(writer->data + writer->length, text, length);
    writer->length += length;
}

static void put_text(Writer *writer, Text text) {
    put(writer, "\"", 1);
    size_t start = 0;
    for (size_t i = 0; i < text.length; i++) {
        unsigned char c = (unsigned char)text.data[i];
        if (c >= 0x20 && c != '"' && c != '\\') {
            continue;
        }
        char escape[8];
        int  length = c == '\n'  ? snprintf(escape, sizeof(escape), "\\n")
                      : c < 0x20 ? snprintf(escape, sizeof(escape), "\\u%04x", c)
                                 : snprintf(escape, sizeof(escape), "\\%c", c);
        put(writer, text.data + start, i - start);
        put(writer, escape, (size_t)length);
        start = i + 1;
    }
    put(writer, text.data + start, text.length - start);
    put(writer, "\"", 1);
}

static void write_any(Writer *writer, int depth);

static int compare(const void *a, const void *b) {
    const Text *x = a, *y = b;
    int         order = memcmp(x->data, y->data, x->length < y->length ? x->length : y->length);
    return order != 0 ? order : (x->length > y->length) - (x->length < y->length);
}

// Sorted by their names, so that the same table always gives the same text
static void write_object(Writer *writer, int table, size_t count, int depth) {
    lua_State *L     = writer->L;
    size_t     i     = 0;
    Text      *names = lua_newuserdatauv(L, count * sizeof(Text), 0);
    for (lua_pushnil(L); lua_next(L, table) != 0; lua_pop(L, 1)) {
        if (lua_type(L, -2) != LUA_TSTRING) {
            refuse(writer, "a table must be a list or have only texts as keys");
        }
        names[i].data = lua_tolstring(L, -2, &names[i].length); // The table keeps it
        i++;
    }
    qsort(names, count, sizeof(Text), compare);
    for (i = 0; i < count; i++) {
        put(writer, i == 0 ? "{" : ",", 1);
        put_text(writer, names[i]);
        put(writer, ":", 1);
        lua_pushlstring(L, names[i].data, names[i].length);
        lua_rawget(L, table);
        write_any(writer, depth + 1);
        lua_pop(L, 1);
    }
    put(writer, count == 0 ? "{}" : "}", count == 0 ? 2 : 1);
    lua_pop(L, 1);
}

static void write_table(Writer *writer, int depth) {
    lua_State *L     = writer->L;
    int        table = lua_gettop(L);
    size_t     count = 0, length = (size_t)lua_rawlen(L, table);
    if (depth >= DEPTH_MAX) {
        refuse(writer, "too many tables in each other, or one that contains itself");
    }
    if (!lua_checkstack(L, 8)) {
        refuse(writer, "not enough memory for the text");
    }
    for (lua_pushnil(L); lua_next(L, table) != 0; lua_pop(L, 1)) {
        count++;
    }
    if (length == 0 || count != length) {
        write_object(writer, table, count, depth);
        return;
    }
    for (size_t i = 0; i < length; i++) {
        put(writer, i == 0 ? "[" : ",", 1);
        lua_rawgeti(L, table, (lua_Integer)i + 1);
        write_any(writer, depth + 1);
        lua_pop(L, 1);
    }
    put(writer, "]", 1);
}

static void write_number(Writer *writer) {
    char   text[40];
    double number = lua_tonumber(writer->L, -1);
    int    length = 0;
    if (lua_isinteger(writer->L, -1)) {
        length = snprintf(text, sizeof(text), "%lld", (long long)lua_tointeger(writer->L, -1));
    } else if (!isfinite(number)) {
        refuse(writer, "JSON has no way to write %f", number);
    } else {
        length = snprintf(text, sizeof(text), "%.15g", number);
        if (strtod(text, nullptr) != number) {
            length = snprintf(text, sizeof(text), "%.17g", number);
        }
    }
    put(writer, text, (size_t)length);
}

// The value on top of the stack, which stays there
static void write_any(Writer *writer, int depth) {
    lua_State *L = writer->L;
    Text       text;
    switch (lua_type(L, -1)) {
        case LUA_TNIL:
            put(writer, "null", 4);
            break;
        case LUA_TBOOLEAN:
            text = text_of(lua_toboolean(L, -1) ? "true" : "false");
            put(writer, text.data, text.length);
            break;
        case LUA_TNUMBER:
            write_number(writer);
            break;
        case LUA_TSTRING:
            text.data = lua_tolstring(L, -1, &text.length);
            put_text(writer, text);
            break;
        case LUA_TTABLE:
            write_table(writer, depth);
            break;
        default:
            refuse(writer, "JSON has no way to write a %s", luaL_typename(L, -1));
    }
}

static int json_write(lua_State *L, Scheduler *scheduler) {
    Arena *arena  = &scheduler->app->call;
    size_t mark   = arena->used; // If this raises, the end of the turn resets it
    Writer writer = { .L = L, .arena = arena };
    lua_gc(L, LUA_GCSTOP);
    write_any(&writer, 0);
    lua_gc(L, LUA_GCRESTART);
    lua_pushlstring(L, writer.data, writer.length);
    arena_reset(arena, mark);
    return 1;
}

static const Function FUNCTIONS[] = {
    { "parse", nullptr, "text: string", "any | error", nullptr,
      "Turns JSON into values of Lua. `null` becomes `nil`, so it is missing in a table." },
    { "write", nullptr, "value?: any", "string", nullptr,
      "Turns a value into JSON on one line, with the keys sorted. A table is a list or has texts as keys; an empty one "
      "becomes `{}`." },
};
static const Provided PROVIDED[] = { json_parse, json_write };

const Module JSON_MODULE = {
    .name           = "json",
    .help           = "The text format of web services and of many programs.",
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};

Provided json_function(const Function *function) {
    for (size_t i = 0; i < sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]); i++) {
        if (function == &FUNCTIONS[i]) {
            return PROVIDED[i];
        }
    }
    return nullptr;
}
