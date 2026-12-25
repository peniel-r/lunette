// How a module describes its functions. The description produces the checks at run time, the reference and the types
// for editors. Modules never see Lua.
#ifndef LUNETTE_MODULE_H
#define LUNETTE_MODULE_H

#include "base/error.h"
#include "base/text.h"
#include "kernel/app.h"

constexpr int PARAMETERS_MAX = 8;

typedef enum {
    VALUE_NONE, // Also for an argument that was left out
    VALUE_BOOLEAN,
    VALUE_INTEGER,
    VALUE_NUMBER,
    VALUE_TEXT,
    VALUE_BLOCK, // Only a result: `text` from malloc with a zero after it. Lua takes it over without a copy
    VALUE_OBJECT,
} ValueKind;

typedef struct {
    ValueKind kind;
    union {
        bool    boolean;
        int64_t integer;
        double  number;
        Text    text;   // An argument is valid until the function returns
        void   *object; // Never nullptr in an argument
        Handle  handle; // In a result
    };
} Value;

typedef struct {
    App  *app;
    Value arguments[PARAMETERS_MAX]; // For a method, the first one is the object
    Value result;
    Error error;
} Call;

typedef enum {
    CALL_OK,
    CALL_FAILED, // `error` says why. Lua gets nil and the error
    CALL_MISUSE, // The program is wrong. Raises `error.message` in Lua
} CallStatus;

typedef struct {
    const char *name; // "open", or "Sound:play" for a method
    CallStatus (*run)(Call *call);
    // "path: string, speed?: number". Types: boolean, integer, number, string, and the module's own
    const char *parameters;
    // "", "Sound", "string?" when it can be nil. With "| error" it can fail; only "error" gives true
    const char *result;
    const char *capability; // nullptr: none
    const char *help;       // One sentence
} Function;

typedef struct {
    const char              *name, *help;
    const ObjectType *const *types; // Ends with nullptr
    const Function          *functions;
    size_t                   function_count;
} Module;

// `return call_fail(call, ...)`
[[gnu::format(printf, 4, 5)]] CallStatus call_fail(Call *call, const char *code, const char *op, const char *format,
                                                   ...);
CallStatus                               call_fail_os(Call *call, const char *op, uint32_t os);
[[gnu::format(printf, 2, 3)]] CallStatus call_misuse(Call *call, const char *format, ...);
// Hands the object to the app. If that fails, destroys it
CallStatus call_return_object(Call *call, const ObjectType *type, void *object);

// ---- For the layers that read descriptions

typedef struct {
    Text              name;
    ValueKind         kind;
    const ObjectType *type; // For VALUE_OBJECT
    bool              optional;
} Parameter;

typedef struct {
    Text      name;                       // Without the type
    bool      is_method;                  // Then the first parameter is "self"
    Parameter parameters[PARAMETERS_MAX]; // Optional ones come last
    int       count;
    Parameter result; // Without a name
    bool      can_fail;
} Signature;

// False if the description is wrong
[[nodiscard]] bool signature_parse(const Module *module, const Function *function, Signature *signature, Error *error);

const char *parameter_type_name(const Parameter *parameter);

#endif
