#include "kernel/module.h"

#include <stdarg.h>
#include <stdio.h>
#include <windows.h>

static CallStatus fail(Call *call, CallStatus status, const char *code, const char *op, const char *format,
                       va_list arguments) {
    call->error.code = code;
    call->error.op   = op;
    call->error.os   = 0;
    vsnprintf(call->error.message, sizeof(call->error.message), format, arguments);
    return status;
}

CallStatus call_fail(Call *call, const char *code, const char *op, const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    CallStatus status = fail(call, CALL_FAILED, code, op, format, arguments);
    va_end(arguments);
    return status;
}

CallStatus call_fail_os(Call *call, const char *op, uint32_t os) {
    error_set_os(&call->error, op, os);
    return CALL_FAILED;
}

CallStatus call_misuse(Call *call, const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    CallStatus status = fail(call, CALL_MISUSE, "misuse", "", format, arguments);
    va_end(arguments);
    return status;
}

CallStatus call_wait(Call *call, Operation *operation) {
    if (operation == nullptr) {
        return call_fail(call, "no_memory", "wait", "no memory to wait");
    }
    call->operation = operation;
    return CALL_WAITS;
}

CallStatus call_work(Call *call, Operation *operation) {
    if (operation != nullptr && !loop_start(call->app->loop, operation)) {
        uint32_t os = GetLastError();
        operation->destroy(operation);
        return call_fail_os(call, "start", os);
    }
    return call_wait(call, operation);
}

CallStatus call_return_object(Call *call, const ObjectType *type, void *object) {
    if (!handles_add(&call->app->handles, type, object, &call->result.handle)) {
        type->destroy(object);
        return call_fail(call, "no_memory", "create", "no memory for another %s", type->name);
    }
    call->result.kind = VALUE_OBJECT;
    return CALL_OK;
}

// ---- Descriptions

static const struct {
    const char *name;
    ValueKind   kind;
} KINDS[] = { { "boolean", VALUE_BOOLEAN }, { "integer", VALUE_INTEGER },   { "number", VALUE_NUMBER },
              { "string", VALUE_TEXT },     { "function", VALUE_FUNCTION }, { "any", VALUE_ANY } };

const char *parameter_type_name(const Parameter *parameter) {
    for (size_t i = 0; i < sizeof(KINDS) / sizeof(KINDS[0]); i++) {
        if (KINDS[i].kind == parameter->kind) {
            return KINDS[i].name;
        }
    }
    return parameter->kind == VALUE_OBJECT ? parameter->type->name : "nil";
}

static bool cut_question_mark(Text *text) {
    bool found = text->length > 0 && text->data[text->length - 1] == '?';
    text->length -= found;
    return found;
}

static bool is_name(Text text) {
    bool ok = text.length > 0 && !(text.data[0] >= '0' && text.data[0] <= '9');
    for (size_t i = 0; i < text.length && ok; i++) {
        char c = text.data[i];
        ok     = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    }
    return ok;
}

static bool find_type(const Module *module, Text name, Parameter *parameter) {
    for (size_t i = 0; i < sizeof(KINDS) / sizeof(KINDS[0]); i++) {
        if (text_equals(name, KINDS[i].name)) {
            parameter->kind = KINDS[i].kind;
            return true;
        }
    }
    for (const ObjectType *const *type = module->types; type != nullptr && *type != nullptr; type++) {
        if (text_equals(name, (*type)->name)) {
            parameter->kind = VALUE_OBJECT;
            parameter->type = *type;
            return true;
        }
    }
    return false;
}

static bool parse_parameters(const Module *module, const Function *function, Signature *signature) {
    Text rest = text_trim(text_of(function->parameters));
    while (rest.length > 0) {
        size_t length = rest.length;
        Text   type   = text_cut(&rest, ',');
        bool   comma  = rest.length < length && rest.data[-1] == ',';
        if (signature->count == PARAMETERS_MAX || (comma && text_trim(rest).length == 0)) {
            return false;
        }
        Parameter *parameter = &signature->parameters[signature->count];
        parameter->name      = text_cut(&type, ':');
        parameter->optional  = cut_question_mark(&parameter->name);
        if (text_equals(parameter->name, "...") && !parameter->optional) {
            *parameter             = (Parameter){};
            signature->is_variadic = true;
            return text_equals(text_trim(type), "any") && !comma;
        }
        if (!is_name(parameter->name) || !find_type(module, text_trim(type), parameter) ||
            (signature->count > 0 && parameter[-1].optional && !parameter->optional)) {
            return false;
        }
        signature->count++;
    }
    return true;
}

static bool parse_result(const Module *module, const Function *function, Signature *signature) {
    Text rest = text_trim(text_of(function->result)), after = rest;
    if (text_equals(text_cut(&after, ' '), "later")) {
        signature->waits = true;
        rest             = text_trim(after);
    }
    Text type = text_cut(&rest, '|');
    Text more = text_trim(rest);
    if (strchr(function->result, '|') != nullptr && !text_equals(more, "error")) {
        return false;
    }
    if (text_equals(type, "error") && more.length == 0) {
        signature->can_fail = true;
        return true; // `true` when all went well
    }
    signature->can_fail        = text_equals(more, "error");
    signature->result.optional = cut_question_mark(&type);
    return (type.length == 0 && !signature->can_fail && !signature->result.optional) ||
           find_type(module, type, &signature->result);
}

bool signature_parse(const Module *module, const Function *function, Signature *signature, Error *error) {
    *signature = (Signature){};
    Text name  = text_of(function->name);
    Text type  = memchr(name.data, ':', name.length) != nullptr ? text_cut(&name, ':') : (Text){};
    bool ok    = true;
    if (type.data != nullptr) {
        signature->is_method          = true;
        signature->count              = 1;
        signature->parameters[0].name = text_of("self");
        ok = find_type(module, type, &signature->parameters[0]) && signature->parameters[0].kind == VALUE_OBJECT;
    }
    signature->name = name;
    ok              = ok && is_name(name) && function->help[0] != 0 && parse_parameters(module, function, signature) &&
                      parse_result(module, function, signature);
    // Modules never see Lua, so they cannot do anything with its values
    bool has_lua = signature->is_variadic || signature->result.kind >= VALUE_FUNCTION;
    for (int i = 0; i < signature->count; i++) {
        has_lua = has_lua || signature->parameters[i].kind >= VALUE_FUNCTION;
    }
    ok = ok && !(has_lua && function->run != nullptr);
    return ok || error_set(error, "invalid", "describe", "%s.%s has a wrong description", module->name, function->name);
}
