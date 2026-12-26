#include "modules/buffer.h"
#include "modules/modules.h"

#include <stdckdint.h>

static const struct {
    const char *name;
    size_t      size;
    double      min, max; // Of integers. Both 0: any number
} ELEMENTS[] = {
    [ELEMENT_U8]  = { "u8", 1, 0, UINT8_MAX },
    [ELEMENT_I16] = { "i16", 2, INT16_MIN, INT16_MAX },
    [ELEMENT_I32] = { "i32", 4, INT32_MIN, INT32_MAX },
    [ELEMENT_F32] = { "f32", 4, 0, 0 },
    [ELEMENT_F64] = { "f64", 8, 0, 0 },
};

typedef struct {
    App        *app;
    ElementKind kind;
    size_t      count;
    uint8_t    *data;
} Buffer;

static size_t size_of(const Buffer *buffer) {
    return buffer->count * ELEMENTS[buffer->kind].size;
}

static void destroy(void *object) {
    Buffer *buffer = object;
    app_free(buffer->app, buffer->data, size_of(buffer));
    app_free(buffer->app, buffer, sizeof(*buffer));
}

const ObjectType BUFFER_TYPE = { .name = "Buffer", .destroy = destroy };

BufferView buffer_view(const void *object) {
    const Buffer *buffer = object;
    return (BufferView){ buffer->kind, buffer->count, size_of(buffer), buffer->data };
}

void *buffer_create(App *app, ElementKind kind, size_t count) {
    size_t  size;
    Buffer *buffer = app_allocate(app, sizeof(*buffer));
    if (buffer == nullptr) {
        return nullptr;
    }
    *buffer = (Buffer){ .app = app, .kind = kind };
    if (!ckd_mul(&size, count, ELEMENTS[kind].size)) {
        buffer->data  = app_allocate(app, size);
        buffer->count = buffer->data != nullptr ? count : 0;
    }
    if (buffer->data == nullptr) {
        app_free(app, buffer, sizeof(*buffer));
        return nullptr;
    }
    return buffer;
}

static CallStatus buffer_new(Call *call) {
    Text    name  = call->arguments[0].text;
    int64_t count = call->arguments[1].integer;
    size_t  kind  = 0;
    while (kind < sizeof(ELEMENTS) / sizeof(ELEMENTS[0]) && !text_equals(name, ELEMENTS[kind].name)) {
        kind++;
    }
    if (kind == sizeof(ELEMENTS) / sizeof(ELEMENTS[0])) {
        return call_misuse(call, "kind must be u8, i16, i32, f32 or f64");
    }
    if (count < 0) {
        return call_misuse(call, "count must not be negative");
    }
    Buffer *buffer = buffer_create(call->app, (ElementKind)kind, (size_t)count);
    if (buffer == nullptr) {
        return call_fail(call, "no_memory", "create", "no memory for %lld elements", (long long)count);
    }
    return call_return_object(call, &BUFFER_TYPE, buffer);
}

static CallStatus check_index(Call *call, const Buffer *buffer, int64_t index) {
    return index >= 1 && (uint64_t)index <= buffer->count
               ? CALL_OK
               : call_misuse(call, "index %lld is outside of 1 to %zu", (long long)index, buffer->count);
}

static CallStatus check_value(Call *call, const Buffer *buffer, double value) {
    double min = ELEMENTS[buffer->kind].min, max = ELEMENTS[buffer->kind].max;
    if (max == 0 || (value >= min && value <= max)) { // False for NaN
        return CALL_OK;
    }
    return call_misuse(call, "%g does not fit into %s", value, ELEMENTS[buffer->kind].name);
}

// Rounds toward zero. The caller has checked index and value
static void store(Buffer *buffer, size_t index, double value) {
    uint8_t *place = buffer->data + index * ELEMENTS[buffer->kind].size;
    switch (buffer->kind) {
        case ELEMENT_U8:
            *place = (uint8_t)value;
            break;
        case ELEMENT_I16:
            *(int16_t *)place = (int16_t)value;
            break;
        case ELEMENT_I32:
            *(int32_t *)place = (int32_t)value;
            break;
        case ELEMENT_F32:
            *(float *)place = (float)value;
            break;
        case ELEMENT_F64:
            *(double *)place = value;
            break;
    }
}

static CallStatus buffer_count(Call *call) {
    const Buffer *buffer = call->arguments[0].object;
    call->result         = (Value){ .kind = VALUE_INTEGER, .integer = (int64_t)buffer->count };
    return CALL_OK;
}

static CallStatus buffer_get(Call *call) {
    const Buffer *buffer = call->arguments[0].object;
    int64_t       index  = call->arguments[1].integer;
    if (check_index(call, buffer, index) != CALL_OK) {
        return CALL_MISUSE;
    }
    const uint8_t *place = buffer->data + (size_t)(index - 1) * ELEMENTS[buffer->kind].size;
    switch (buffer->kind) {
        case ELEMENT_U8:
            call->result = (Value){ .kind = VALUE_INTEGER, .integer = *place };
            break;
        case ELEMENT_I16:
            call->result = (Value){ .kind = VALUE_INTEGER, .integer = *(const int16_t *)place };
            break;
        case ELEMENT_I32:
            call->result = (Value){ .kind = VALUE_INTEGER, .integer = *(const int32_t *)place };
            break;
        case ELEMENT_F32:
            call->result = (Value){ .kind = VALUE_NUMBER, .number = *(const float *)place };
            break;
        case ELEMENT_F64:
            call->result = (Value){ .kind = VALUE_NUMBER, .number = *(const double *)place };
            break;
    }
    return CALL_OK;
}

static CallStatus buffer_set(Call *call) {
    Buffer *buffer = call->arguments[0].object;
    int64_t index  = call->arguments[1].integer;
    double  value  = call->arguments[2].number;
    if (check_index(call, buffer, index) != CALL_OK || check_value(call, buffer, value) != CALL_OK) {
        return CALL_MISUSE;
    }
    store(buffer, (size_t)index - 1, value);
    return CALL_OK;
}

static CallStatus buffer_fill(Call *call) {
    Buffer *buffer = call->arguments[0].object;
    double  value  = call->arguments[1].number;
    if (check_value(call, buffer, value) != CALL_OK) {
        return CALL_MISUSE;
    }
    for (size_t i = 0; i < buffer->count; i++) {
        store(buffer, i, value);
    }
    return CALL_OK;
}

static CallStatus buffer_copy(Call *call) {
    Buffer       *buffer = call->arguments[0].object;
    const Buffer *from   = call->arguments[1].object;
    int64_t       at     = call->arguments[2].kind != VALUE_NONE ? call->arguments[2].integer : 1;
    if (buffer->kind != from->kind) {
        return call_misuse(call, "cannot copy %s into %s", ELEMENTS[from->kind].name, ELEMENTS[buffer->kind].name);
    }
    if (at < 1 || (uint64_t)at - 1 > buffer->count || from->count > buffer->count - (size_t)(at - 1)) {
        return call_misuse(call, "%zu elements at %lld do not fit into %zu", from->count, (long long)at, buffer->count);
    }
    size_t size = ELEMENTS[buffer->kind].size;
    memmove(buffer->data + (size_t)(at - 1) * size, from->data, size_of(from)); // It may be the same buffer
    return CALL_OK;
}

static CallStatus buffer_bytes(Call *call) {
    const Buffer *buffer = call->arguments[0].object;
    call->result         = (Value){ .kind = VALUE_TEXT, .text = { (const char *)buffer->data, size_of(buffer) } };
    return CALL_OK;
}

static const Function FUNCTIONS[] = {
    { "new", buffer_new, "kind: string, count: integer", "Buffer | error", nullptr,
      "Creates numbers that are all 0. The kind is u8, i16, i32, f32 or f64." },
    { "Buffer:count", buffer_count, "", "integer", nullptr, "Says how many numbers it holds." },
    { "Buffer:get", buffer_get, "index: integer", "number", nullptr, "Reads a number. The first has index 1." },
    { "Buffer:set", buffer_set, "index: integer, value: number", "", nullptr,
      "Writes a number. Integers are rounded toward zero, and must fit." },
    { "Buffer:fill", buffer_fill, "value: number", "", nullptr, "Writes the same number everywhere." },
    { "Buffer:copy", buffer_copy, "from: Buffer, at?: integer", "", nullptr,
      "Writes all numbers of another buffer of the same kind, starting at an index." },
    { "Buffer:bytes", buffer_bytes, "", "string", nullptr, "Copies the memory of the buffer into a string." },
};

const Module BUFFER_MODULE = {
    .name           = "buffer",
    .help           = "Memory outside of Lua, for pixels, samples and vertices.",
    .types          = (const ObjectType *const[]){ &BUFFER_TYPE, nullptr },
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
