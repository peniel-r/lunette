// Calls between the two processes of an isolated app, see DESIGN.md. Both are the same program, so nothing here has to
// be understood by another version. What comes from the app is input from outside: every length and kind is checked.
#ifndef LUNETTE_WIRE_H
#define LUNETTE_WIRE_H

#include "kernel/module.h"

constexpr size_t MESSAGE_MAX = 80 << 20; // A file has at most 64 MB

// ---- Values as bytes. After the first problem, nothing more is written or read, so only the end has to be checked

typedef struct WireWriter {
    char  *data; // From malloc
    size_t length, capacity;
    bool   failed; // No memory, or too much
} WireWriter;

void writer_number(WireWriter *writer, uint64_t number);
void writer_text(WireWriter *writer, Text text);
void writer_value(WireWriter *writer, const Value *value); // An object as its `handle`
void writer_error(WireWriter *writer, const Error *error);
void writer_free(WireWriter *writer);

typedef struct WireReader {
    const char *data;
    size_t      left;
    bool        failed;
} WireReader;

uint64_t reader_number(WireReader *reader);
Text     reader_text(WireReader *reader); // Points into the message, with a zero after it
// Of this kind and no other. Lists lie in the arena. With `handles`, an object must be one of them, and becomes
// `object`. Without, it stays a `handle`
Value reader_value(WireReader *reader, Arena *arena, const Parameter *parameter, const Handles *handles);
void  reader_error(WireReader *reader, Error *error);
bool  reader_end(const WireReader *reader); // All was fine, and nothing is left

// ---- Functions that work outside, by their numbers

typedef struct {
    const Module   *module;
    const Function *function;
    Signature       signature;
} WireFunction;

typedef struct {
    WireFunction *functions; // In the arena
    size_t        count;
} WireTable;

[[nodiscard]] bool wire_table(WireTable *table, Arena *arena, const Module *const *modules, size_t count, Error *error);
// The count of the table if it is not among them
size_t wire_find(const WireTable *table, const Function *function);

// ---- Messages

typedef enum : uint32_t {
    MESSAGE_START,  // To the app: what it is
    MESSAGE_CALL,   // From the app: arguments. There is exactly one answer
    MESSAGE_CANCEL, // From the app: nobody waits any more. The answer comes all the same
    MESSAGE_CLOSE,  // From the app: an object, as `id` and `function`. There is no answer
    MESSAGE_ANSWER, // To the app: a CallStatus, then the result or an error
} MessageKind;

typedef struct {
    uint32_t    size; // Of what follows
    MessageKind kind;
    uint32_t    id, function; // Of a call
} Message;

// Two pipes, or one end of each
typedef struct {
    void *in, *out;
} Wire;

// Only one thread at a time. False if the other side is gone
[[nodiscard]] bool wire_send(const Wire *wire, Message message, const WireWriter *body);
// Waits for the next one. `body` is from malloc, with a zero at its end. False if the other side is gone, sends too
// much, or there is no memory
[[nodiscard]] bool wire_receive(const Wire *wire, Message *message, char **body);

#endif
