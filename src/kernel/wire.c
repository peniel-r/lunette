#include "kernel/wire.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

constexpr int DEPTH_MAX = 32; // Of lists in each other, as for tables of Lua

// ---- Writing

static void write_bytes(WireWriter *writer, const void *data, size_t size) {
    if (writer->failed || size > MESSAGE_MAX - writer->length) {
        writer->failed = true;
        return;
    }
    if (writer->length + size > writer->capacity) {
        size_t capacity = (writer->length + size) * 2 + 64;
        char  *grown    = realloc(writer->data, capacity);
        if (grown == nullptr) {
            writer->failed = true;
            return;
        }
        writer->data     = grown;
        writer->capacity = capacity;
    }
    if (size > 0) {
        memcpy(writer->data + writer->length, data, size);
        writer->length += size;
    }
}

void writer_number(WireWriter *writer, uint64_t number) {
    write_bytes(writer, &number, sizeof(number));
}

void writer_text(WireWriter *writer, Text text) {
    writer_number(writer, text.length);
    write_bytes(writer, text.data, text.length);
    write_bytes(writer, "", 1); // Modules may use it as a string of C
}

void writer_value(WireWriter *writer, const Value *value) {
    // A block is a text that Lua takes over, and other processes cannot
    uint8_t kind = (uint8_t)(value->kind == VALUE_BLOCK ? VALUE_TEXT : value->kind);
    write_bytes(writer, &kind, 1);
    switch (value->kind) {
        case VALUE_NONE:
            break;
        case VALUE_BOOLEAN:
            write_bytes(writer, &(uint8_t){ value->boolean }, 1);
            break;
        case VALUE_INTEGER:
            write_bytes(writer, &value->integer, sizeof(value->integer));
            break;
        case VALUE_NUMBER:
            write_bytes(writer, &value->number, sizeof(value->number));
            break;
        case VALUE_TEXT:
            writer_text(writer, value->text);
            break;
        case VALUE_BLOCK:
            writer_text(writer, (Text){ *value->block.owner, value->block.length });
            break;
        case VALUE_RECORD:
        case VALUE_LIST:
        case VALUE_MAP:
            writer_number(writer, value->list.count);
            for (size_t i = 0; i < value->list.count && !writer->failed; i++) {
                writer_value(writer, &value->list.items[i]);
            }
            break;
        case VALUE_OBJECT:
            write_bytes(writer, &value->handle, sizeof(value->handle));
            break;
        case VALUE_FUNCTION:
        case VALUE_ANY:
            writer->failed = true;
            break;
    }
}

void writer_error(WireWriter *writer, const Error *error) {
    writer_text(writer, text_of(error->code != nullptr ? error->code : "failed"));
    writer_text(writer, text_of(error->op != nullptr ? error->op : ""));
    writer_text(writer, text_of(error->message));
    writer_number(writer, error->os);
}

void writer_free(WireWriter *writer) {
    free(writer->data);
    *writer = (WireWriter){};
}

// ---- Reading

static bool read_bytes(WireReader *reader, void *data, size_t size) {
    if (reader->failed || size > reader->left) {
        reader->failed = true;
        memset(data, 0, size);
        return false;
    }
    memcpy(data, reader->data, size);
    reader->data += size;
    reader->left -= size;
    return true;
}

uint64_t reader_number(WireReader *reader) {
    uint64_t number;
    read_bytes(reader, &number, sizeof(number));
    return number;
}

Text reader_text(WireReader *reader) {
    uint64_t length = reader_number(reader);
    if (reader->failed || length >= reader->left || reader->data[length] != 0) { // `>=`: a zero comes after it
        reader->failed = true;
        return (Text){ "", 0 };
    }
    Text text = { reader->data, (size_t)length };
    reader->data += length + 1;
    reader->left -= length + 1;
    return text;
}

static Value read_any(WireReader *reader, Arena *arena, const Parameter *parameter, const Handles *handles, int depth);

static void read_items(WireReader *reader, Arena *arena, const Parameter *parameter, const Handles *handles, int depth,
                       Value *value) {
    uint64_t  count  = reader_number(reader);
    bool      record = parameter->kind == VALUE_RECORD;
    Parameter item   = record ? (Parameter){} : parameter_item(parameter);
    Value    *items  = nullptr;
    // Each value needs a byte, so the message itself limits how many there can be
    if (!reader->failed && depth < DEPTH_MAX && count <= reader->left &&
        (!record || count == (uint64_t)parameter->record->count) && (parameter->kind != VALUE_MAP || count % 2 == 0)) {
        items = arena_push(arena, (size_t)count * sizeof(Value), alignof(Value));
    }
    if (items == nullptr) {
        reader->failed = true;
        return;
    }
    static const Parameter KEY = { .kind = VALUE_TEXT };
    for (size_t i = 0; i < count && !reader->failed; i++) {
        const Parameter *of = record                                       ? &parameter->record->fields[i]
                              : parameter->kind == VALUE_MAP && i % 2 == 0 ? &KEY
                                                                           : &item;
        items[i]            = read_any(reader, arena, of, handles, depth + 1);
    }
    value->list.items = items;
    value->list.count = (size_t)count;
}

static Value read_any(WireReader *reader, Arena *arena, const Parameter *parameter, const Handles *handles, int depth) {
    Value   value = {};
    uint8_t kind, flag;
    read_bytes(reader, &kind, 1);
    if (reader->failed || (kind == VALUE_NONE && parameter->optional)) {
        return value;
    }
    bool is_whole = kind == VALUE_INTEGER && parameter->kind == VALUE_NUMBER; // Results may be
    if (kind != (uint8_t)parameter->kind && !is_whole) {
        reader->failed = true;
        return value;
    }
    value.kind = (ValueKind)kind;
    switch (value.kind) {
        case VALUE_BOOLEAN:
            read_bytes(reader, &flag, 1);
            value.boolean = flag != 0;
            break;
        case VALUE_INTEGER:
            read_bytes(reader, &value.integer, sizeof(value.integer));
            break;
        case VALUE_NUMBER:
            read_bytes(reader, &value.number, sizeof(value.number));
            break;
        case VALUE_TEXT:
            value.text = reader_text(reader);
            break;
        case VALUE_RECORD:
        case VALUE_LIST:
        case VALUE_MAP:
            read_items(reader, arena, parameter, handles, depth, &value);
            break;
        case VALUE_OBJECT: {
            Handle handle;
            read_bytes(reader, &handle, sizeof(handle));
            if (handles == nullptr) {
                value.handle = handle;
            } else {
                value.object   = handles_get(handles, handle, parameter->type);
                reader->failed = reader->failed || value.object == nullptr;
            }
            break;
        }
        case VALUE_NONE:
        case VALUE_BLOCK:
        case VALUE_FUNCTION:
        case VALUE_ANY:
            reader->failed = true;
            break;
    }
    return reader->failed ? (Value){} : value;
}

Value reader_value(WireReader *reader, Arena *arena, const Parameter *parameter, const Handles *handles) {
    return read_any(reader, arena, parameter, handles, 0);
}

void reader_error(WireReader *reader, Error *error) {
    error->code  = reader_text(reader).data;
    error->op    = reader_text(reader).data;
    Text message = reader_text(reader);
    snprintf(error->message, sizeof(error->message), "%s", message.data);
    error->os = (uint32_t)reader_number(reader);
}

bool reader_end(const WireReader *reader) {
    return !reader->failed && reader->left == 0;
}

// ---- Functions

bool wire_table(WireTable *table, Arena *arena, const Module *const *modules, size_t count, Error *error) {
    Records records = { .arena = arena };
    size_t  all     = 0;
    for (size_t i = 0; i < count; i++) {
        all += modules[i]->function_count;
    }
    *table = (WireTable){ .functions = arena_push(arena, all * sizeof(WireFunction), alignof(WireFunction)) };
    if (table->functions == nullptr) {
        return error_set(error, "no_memory", "describe", "no memory for the functions");
    }
    for (size_t i = 0; i < count; i++) {
        for (size_t j = 0; j < modules[i]->function_count; j++) {
            WireFunction *function = &table->functions[table->count++];
            *function              = (WireFunction){ .module = modules[i], .function = &modules[i]->functions[j] };
            if (!signature_parse(modules[i], function->function, &records, &function->signature, error)) {
                return false;
            }
        }
    }
    return true;
}

size_t wire_find(const WireTable *table, const Function *function) {
    size_t i = 0;
    while (i < table->count && table->functions[i].function != function) {
        i++;
    }
    return i;
}

// ---- Messages

static bool send_bytes(HANDLE pipe, const void *data, size_t size) {
    constexpr DWORD PIECE = 1 << 20;
    for (size_t done = 0; done < size;) {
        DWORD count = 0;
        if (!WriteFile(pipe, (const char *)data + done, size - done < PIECE ? (DWORD)(size - done) : PIECE, &count,
                       nullptr)) {
            return false;
        }
        done += count;
    }
    return true;
}

static bool receive_bytes(HANDLE pipe, void *data, size_t size) {
    constexpr DWORD PIECE = 1 << 20;
    for (size_t done = 0; done < size;) {
        DWORD count = 0;
        if (!ReadFile(pipe, (char *)data + done, size - done < PIECE ? (DWORD)(size - done) : PIECE, &count, nullptr) ||
            count == 0) {
            return false;
        }
        done += count;
    }
    return true;
}

bool wire_send(const Wire *wire, Message message, const WireWriter *body) {
    message.size = body != nullptr ? (uint32_t)body->length : 0;
    return send_bytes(wire->out, &message, sizeof(message)) &&
           (message.size == 0 || send_bytes(wire->out, body->data, body->length));
}

bool wire_receive(const Wire *wire, Message *message, char **body) {
    *body = nullptr;
    if (!receive_bytes(wire->in, message, sizeof(*message)) || message->size > MESSAGE_MAX ||
        (*body = malloc((size_t)message->size + 1)) == nullptr) {
        return false;
    }
    (*body)[message->size] = 0;
    if (!receive_bytes(wire->in, *body, message->size)) {
        free(*body);
        *body = nullptr;
        return false;
    }
    return true;
}
