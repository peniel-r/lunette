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

static const char *plain_name(const Parameter *parameter, ValueKind kind) {
    for (size_t i = 0; i < sizeof(KINDS) / sizeof(KINDS[0]); i++) {
        if (KINDS[i].kind == kind) {
            return KINDS[i].name;
        }
    }
    return kind == VALUE_OBJECT ? parameter->type->name : kind == VALUE_RECORD ? parameter->record->type->name : "nil";
}

const char *parameter_type_name(const Parameter *parameter, char buffer[static 64]) {
    if (parameter->takes_text) {
        return "number|string";
    }
    if (parameter->kind != VALUE_LIST && parameter->kind != VALUE_MAP) {
        return plain_name(parameter, parameter->kind);
    }
    snprintf(buffer, 64, "%s%s%s", plain_name(parameter, parameter->item), parameter->kind == VALUE_LIST ? "[]" : "{}",
             parameter->lists > 0 ? "[]" : "");
    return buffer;
}

bool parameter_matches(const Parameter *parameter, ValueKind kind) {
    return kind == parameter->kind || (kind == VALUE_NONE && parameter->optional) ||
           (kind == VALUE_INTEGER && parameter->kind == VALUE_NUMBER) || (kind == VALUE_TEXT && parameter->takes_text);
}

Parameter parameter_item(const Parameter *parameter) {
    Parameter item = *parameter;
    item.kind      = parameter->lists > 0 ? VALUE_LIST : parameter->item;
    item.lists     = 0;
    item.optional  = false;
    item.is_rest   = false;
    return item;
}

static bool cut_end(Text *text, const char *end) {
    size_t length = strlen(end);
    bool   found  = text->length >= length && memcmp(text->data + text->length - length, end, length) == 0;
    text->length -= found ? length : 0;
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

static const ObjectType *find_object_type(const ObjectType *const *types, Text name) {
    for (; types != nullptr && *types != nullptr; types++) {
        if (text_equals(name, (*types)->name)) {
            return *types;
        }
    }
    return nullptr;
}

static bool find_plain_type(const Module *module, Text name, Records *records, Parameter *parameter) {
    for (size_t i = 0; i < sizeof(KINDS) / sizeof(KINDS[0]); i++) {
        if (text_equals(name, KINDS[i].name)) {
            parameter->kind = KINDS[i].kind;
            return true;
        }
    }
    const ObjectType *own = find_object_type(module->types, name);
    parameter->type       = own != nullptr ? own : find_object_type(module->uses, name);
    if (parameter->type != nullptr) {
        parameter->kind = VALUE_OBJECT;
        return true;
    }
    for (const RecordType *type = module->records; type != nullptr && type->name != nullptr; type++) {
        Error ignored;
        if (text_equals(name, type->name)) {
            parameter->kind = VALUE_RECORD;
            return record_parse(module, type, records, &parameter->record, &ignored);
        }
    }
    return false;
}

static bool find_type(const Module *module, Text name, Records *records, Parameter *parameter) {
    if (text_equals(name, "number|string")) {
        parameter->kind       = VALUE_NUMBER;
        parameter->takes_text = true;
        return true;
    }
    parameter->lists    = cut_end(&name, "[][]");
    ValueKind container = parameter->lists > 0 || cut_end(&name, "[]") ? VALUE_LIST
                          : cut_end(&name, "{}")                       ? VALUE_MAP
                                                                       : VALUE_NONE;
    if (!find_plain_type(module, name, records, parameter)) {
        return false;
    }
    if (container != VALUE_NONE) {
        parameter->item = parameter->kind;
        parameter->kind = container;
    }
    return parameter->item < VALUE_FUNCTION;
}

// "name?: type"
static bool parse_parameter(const Module *module, Text text, Records *records, Parameter *parameter) {
    parameter->name     = text_cut(&text, ':');
    parameter->optional = cut_end(&parameter->name, "?");
    return is_name(parameter->name) && find_type(module, text_trim(text), records, parameter);
}

// "...: type"
static bool parse_rest(const Module *module, Text text, Records *records, Parameter *parameter) {
    parameter->name    = text_cut(&text, ':');
    parameter->is_rest = true;
    if (!text_equals(parameter->name, "...") || !find_plain_type(module, text_trim(text), records, parameter)) {
        return false;
    }
    parameter->item = parameter->kind;
    parameter->kind = VALUE_LIST;
    return parameter->item < VALUE_FUNCTION;
}

bool record_parse(const Module *module, const RecordType *type, Records *records, const Record **record, Error *error) {
    for (*record = records->first; *record != nullptr; *record = (*record)->next) {
        if ((*record)->type == type) {
            return true;
        }
    }
    Text rest  = text_trim(text_of(type->fields));
    int  count = 1;
    for (size_t i = 0; i < rest.length; i++) {
        count += rest.data[i] == ',';
    }
    Record *new = arena_push(records->arena, sizeof(*new), alignof(Record));
    if (new == nullptr ||
        (new->fields = arena_push(records->arena, (size_t)count * sizeof(Parameter), alignof(Parameter))) == nullptr) {
        return error_set(error, "no_memory", "describe", "no memory for %s", type->name);
    }
    new->type      = type;
    new->next      = records->first;
    records->first = new; // Already now, because it may contain itself
    *record        = new;
    bool ok        = type->help[0] != 0 && is_name(text_of(type->name));
    for (; new->count < count && ok; new->count++) {
        Parameter *field = &new->fields[new->count];
        Text       text  = text_cut(&rest, ',');
        if (new->count == count - 1 && text.length >= 3 && memcmp(text.data, "...", 3) == 0) {
            ok = parse_rest(module, text, records, field);
        } else {
            ok = parse_parameter(module, text, records, field) && field->kind != VALUE_ANY;
        }
    }
    return ok || error_set(error, "invalid", "describe", "%s.%s has a wrong description", module->name, type->name);
}

static bool parse_parameters(const Module *module, const Function *function, Records *records, Signature *signature) {
    Text rest = text_trim(text_of(function->parameters));
    while (rest.length > 0) {
        size_t length = rest.length;
        Text   type   = text_cut(&rest, ',');
        bool   comma  = rest.length < length && rest.data[-1] == ',';
        if (signature->count == PARAMETERS_MAX || (comma && text_trim(rest).length == 0)) {
            return false;
        }
        if (type.length >= 3 && memcmp(type.data, "...", 3) == 0) {
            signature->is_variadic = true;
            return text_equals(text_cut(&type, ':'), "...") && text_equals(text_trim(type), "any") && !comma;
        }
        Parameter *parameter = &signature->parameters[signature->count];
        if (!parse_parameter(module, type, records, parameter) ||
            (signature->count > 0 && parameter[-1].optional && !parameter->optional)) {
            return false;
        }
        signature->count++;
    }
    return true;
}

static bool parse_result(const Module *module, const Function *function, Records *records, Signature *signature) {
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
    signature->result.optional = cut_end(&type, "?");
    return (type.length == 0 && !signature->can_fail && !signature->result.optional) ||
           find_type(module, type, records, &signature->result);
}

bool signature_parse(const Module *module, const Function *function, Records *records, Signature *signature,
                     Error *error) {
    *signature = (Signature){};
    Text name  = text_of(function->name);
    Text type  = memchr(name.data, ':', name.length) != nullptr ? text_cut(&name, ':') : (Text){};
    bool ok    = true;
    if (type.data != nullptr) {
        signature->is_method          = true;
        signature->count              = 1;
        signature->parameters[0].name = text_of("self");
        ok                            = find_object_type(module->types, type) != nullptr &&
                                        find_type(module, type, records, &signature->parameters[0]) &&
                                        signature->parameters[0].kind == VALUE_OBJECT;
    }
    signature->name = name;
    ok = ok && is_name(name) && function->help[0] != 0 && parse_parameters(module, function, records, signature) &&
         parse_result(module, function, records, signature);
    // Modules never see Lua, so they cannot do anything with its values
    bool has_lua = signature->is_variadic || signature->result.kind >= VALUE_FUNCTION;
    for (int i = 0; i < signature->count; i++) {
        has_lua = has_lua || signature->parameters[i].kind == VALUE_ANY;
    }
    ok = ok && !(has_lua && function->run != nullptr);
    return ok || error_set(error, "invalid", "describe", "%s.%s has a wrong description", module->name, function->name);
}
