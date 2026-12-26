// How a module describes its functions. The description produces the checks at run time, the reference and the types
// for editors. Modules never see Lua.
#ifndef LUNETTE_MODULE_H
#define LUNETTE_MODULE_H

#include "base/error.h"
#include "base/text.h"
#include "kernel/app.h"

constexpr int PARAMETERS_MAX = 8;

typedef enum {
    VALUE_NONE, // Also for an argument that was left out, and then the rest is zero
    VALUE_BOOLEAN,
    VALUE_INTEGER,
    VALUE_NUMBER,
    VALUE_TEXT,
    VALUE_BLOCK,  // Only a result: text that Lua takes over without a copy
    VALUE_RECORD, // A table with the fields of a RecordType, in their order
    VALUE_LIST,
    VALUE_MAP, // A table with texts as keys: key, value, key, value
    VALUE_OBJECT,
    VALUE_FUNCTION, // Only an argument
    VALUE_ANY,      // Only for functions that `bind` provides
} ValueKind;

typedef struct Value {
    ValueKind kind;
    union {
        bool    boolean;
        int64_t integer;
        double  number;
        Text    text; // An argument is valid until the function returns
        struct {
            char **owner; // Points to a block from malloc with a zero after `length` bytes. nullptr once Lua has it
            size_t length;
        } block;
        struct {
            struct Value *items;
            size_t        count;
        } list;          // Also of records and maps
        void    *object; // Never nullptr in an argument
        Handle   handle; // In a result
        Callback callback;
    };
} Value;

static inline Value value_boolean(bool value) {
    return (Value){ .kind = VALUE_BOOLEAN, .boolean = value };
}

static inline Value value_integer(int64_t value) {
    return (Value){ .kind = VALUE_INTEGER, .integer = value };
}

static inline Value value_number(double value) {
    return (Value){ .kind = VALUE_NUMBER, .number = value };
}

static inline Value value_text(Text value) {
    return (Value){ .kind = VALUE_TEXT, .text = value };
}

static inline Value value_list(ValueKind kind, Value *items, size_t count) {
    return (Value){ .kind = kind, .list = { items, count } };
}

struct Call {
    App       *app;
    Value      arguments[PARAMETERS_MAX]; // For a method, the first one is the object
    Value      result;
    Error      error;
    Operation *operation;
};

enum CallStatus : int {
    CALL_OK,
    CALL_WAITS,  // From call_wait and call_work
    CALL_FAILED, // `error` says why. Lua gets nil and the error
    CALL_MISUSE, // The program is wrong. Raises `error.message` in Lua
};

typedef struct {
    const char *name;              // "open", or "Sound:play" for a method
    CallStatus (*run)(Call *call); // nullptr: `bind` provides it
    // "path: string, speed?: number". Types: boolean, integer, number, string, function, any, and the module's own, or
    // "number|string", whose value is a VALUE_NUMBER or a VALUE_TEXT.
    // "string[]" is a list, "string[][]" a list of lists, and "string{}" a table with texts as keys. "...: any" at the
    // end takes any others
    const char *parameters;
    // "", "Sound", "string?" when it can be nil. With "| error" it can fail; only "error" gives true. With "later" in
    // front it waits, and needs a task
    const char *result;
    const char *capability; // nullptr: none, or the function checks a Scope by itself
    const char *help;       // One sentence
} Function;

// A table with fixed fields. A field that is not in the description is an error, because it is a typing error
typedef struct {
    const char *name;
    // As the parameters of a function, but any of them can be optional. "...: Box" at the end is for what the table
    // has as a list, and always arrives as a VALUE_LIST
    const char *fields;
    const char *help;
} RecordType;

// A capability that can be limited: app.toml has a list instead of `true`, such as folders
typedef struct {
    const char *name;
    // Whether this can be in the list. Fills the message of the error if not
    bool (*check)(Text value, Error *error);
    const char *help; // What the list may have
} Scope;

typedef struct Module {
    const char              *name, *help;
    const ObjectType *const *types;   // Ends with nullptr
    const ObjectType *const *uses;    // As well: types of other modules that the descriptions name
    const RecordType        *records; // Ends with one without a name
    const Scope             *scopes;  // As well
    const Function          *functions;
    size_t                   function_count;
} Module;

// `return call_fail(call, ...)`
[[gnu::format(printf, 4, 5)]] CallStatus call_fail(Call *call, const char *code, const char *op, const char *format,
                                                   ...);
CallStatus                               call_fail_os(Call *call, const char *op, uint32_t os);
[[gnu::format(printf, 2, 3)]] CallStatus call_misuse(Call *call, const char *format, ...);
// The script goes on when the operation has ended, and other tasks run until then. The arguments are gone by then, so
// the operation needs copies. nullptr: there was no memory for it
CallStatus call_wait(Call *call, Operation *operation);
// The same, and runs its `work` on another thread
CallStatus call_work(Call *call, Operation *operation);
// Hands the object to the app. If that fails, destroys it
CallStatus call_return_object(Call *call, const ObjectType *type, void *object);

// ---- For the layers that read descriptions

typedef struct Record Record;

typedef struct {
    Text              name;
    ValueKind         kind;
    ValueKind         item;   // Of a list or map
    int               lists;  // How many lists there are around the items of a list: 1 for "string[][]"
    const ObjectType *type;   // For VALUE_OBJECT, also as an item
    const Record     *record; // For VALUE_RECORD, also as an item
    bool              optional;
    bool              takes_text; // A VALUE_NUMBER that can be a text as well
    bool              is_rest;    // Of a record: the list "..."
} Parameter;

struct Record {
    const RecordType *type;
    Parameter        *fields;
    int               count;
    Record           *next;
};

// The records that were read so far, so that each is read once, and can contain itself
typedef struct {
    Arena  *arena;
    Record *first;
} Records;

typedef struct {
    Text      name;                       // Without the type
    bool      is_method;                  // Then the first parameter is "self"
    Parameter parameters[PARAMETERS_MAX]; // Optional ones come last
    int       count;
    bool      is_variadic; // Any others may follow
    Parameter result;      // Without a name
    bool      can_fail, waits;
} Signature;

// False if the description is wrong
[[nodiscard]] bool signature_parse(const Module *module, const Function *function, Records *records,
                                   Signature *signature, Error *error);
[[nodiscard]] bool record_parse(const Module *module, const RecordType *type, Records *records, const Record **record,
                                Error *error);

// "integer", or "string[]". The text is in `buffer` or a constant
const char *parameter_type_name(const Parameter *parameter, char buffer[static 64]);
// Whether a value of this kind is what the description says. A number can arrive as an integer
bool parameter_matches(const Parameter *parameter, ValueKind kind);
// Of one item of a list or map
Parameter parameter_item(const Parameter *parameter);

#endif
