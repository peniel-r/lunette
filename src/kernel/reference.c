#include "kernel/reference.h"

#include <string.h>

static void write_text(FILE *file, Text text) {
    fwrite(text.data, 1, text.length, file);
}

// The first parameter that is written down: `self` is not
static int first(const Signature *signature) {
    return signature->is_method ? 1 : 0;
}

static void write_parameter(FILE *file, const Parameter *parameter) {
    char buffer[64];
    write_text(file, parameter->name);
    fprintf(file, "%s: %s", parameter->optional ? "?" : "", parameter_type_name(parameter, buffer));
}

static void write_result(FILE *file, const Signature *signature) {
    char buffer[64];
    bool has_value = signature->result.kind != VALUE_NONE;
    if (has_value || signature->can_fail) {
        fprintf(file, " → `%s%s`%s", has_value ? parameter_type_name(&signature->result, buffer) : "true",
                signature->result.optional ? "?" : "", signature->can_fail ? ", or `nil` and an error" : "");
    }
}

static void write_function(FILE *file, const Module *module, const Function *function, const Signature *signature) {
    if (signature->is_method) {
        fprintf(file, "\n### `%s:", signature->parameters[0].type->name);
    } else {
        fprintf(file, "\n### `%s.", module->name);
    }
    write_text(file, signature->name);
    fputc('(', file);
    for (int i = first(signature); i < signature->count; i++) {
        fputs(i > first(signature) ? ", " : "", file);
        write_parameter(file, &signature->parameters[i]);
    }
    if (signature->is_variadic) {
        fputs(signature->count > first(signature) ? ", ...: any" : "...: any", file);
    }
    fputs(")`", file);
    write_result(file, signature);
    fprintf(file, "\n\n%s", function->help);
    fputs(signature->waits ? " Waits." : "", file);
    if (function->capability != nullptr) {
        fprintf(file, " Needs `%s`.", function->capability);
    }
    fputc('\n', file);
}

// The arena of the records is made and destroyed by the caller
static bool write_records(FILE *file, const Module *module, Records *records, Error *error) {
    for (const RecordType *type = module->records; type != nullptr && type->name != nullptr; type++) {
        const Record *record;
        if (!record_parse(module, type, records, &record, error)) {
            return false;
        }
        fprintf(file, "\n### %s\n\n%s\n\n", type->name, type->help);
        for (int i = 0; i < record->count; i++) {
            char             buffer[64];
            const Parameter *field = &record->fields[i];
            Parameter        item  = parameter_item(field);
            if (field->is_rest) {
                fprintf(file, "- `[1]`, `[2]`, …: `%s`\n", parameter_type_name(&item, buffer));
                continue;
            }
            fputs("- `", file);
            write_parameter(file, field);
            fputs("`\n", file);
        }
    }
    return true;
}

static void write_scopes(FILE *file, const Module *module) {
    for (const Scope *scope = module->scopes; scope != nullptr && scope->name != nullptr; scope++) {
        fprintf(file, "\n`%s` in app.toml is a list of %s, or `true` for all.\n", scope->name, scope->help);
    }
}

static bool write_module(FILE *file, const Module *module, Records *records, Error *error) {
    fprintf(file, "\n## %s\n\n%s\n", module->name, module->help);
    write_scopes(file, module);
    for (size_t i = 0; i < module->function_count; i++) {
        Signature signature;
        if (!signature_parse(module, &module->functions[i], records, &signature, error)) {
            return false;
        }
        write_function(file, module, &module->functions[i], &signature);
    }
    return write_records(file, module, records, error);
}

// The first sentence is enough to find a module
static void write_contents(FILE *file, const Module *const *modules, size_t count) {
    fputs("\n- [Capabilities](#capabilities)\n", file);
    for (size_t i = 0; i < count; i++) {
        const char *help = modules[i]->help, *end = strstr(help, ". ");
        fprintf(file, "- [`%s`](#%s): %.*s\n", modules[i]->name, modules[i]->name,
                (int)(end != nullptr ? end + 1 - help : (ptrdiff_t)strlen(help)), help);
    }
}

static bool is_first(const Module *module, size_t index) {
    for (size_t i = 0; i < index; i++) {
        const char *capability = module->functions[i].capability;
        if (capability != nullptr && strcmp(capability, module->functions[index].capability) == 0) {
            return false;
        }
    }
    return true;
}

static void write_capabilities(FILE *file, const Module *const *modules, size_t count) {
    fputs("\n## Capabilities\n\nWhat app.toml can list below `[capabilities]`. Everything else needs none.\n\n"
          "| Capability | Value | For |\n| --- | --- | --- |\n",
          file);
    for (size_t i = 0; i < count; i++) {
        const Module *module = modules[i];
        for (const Scope *scope = module->scopes; scope != nullptr && scope->name != nullptr; scope++) {
            fprintf(file, "| `%s` | a list of %s, or `true` for all | see [`%s`](#%s) |\n", scope->name, scope->help,
                    module->name, module->name);
        }
        for (size_t j = 0; j < module->function_count; j++) {
            const char *capability = module->functions[j].capability;
            if (capability == nullptr || !is_first(module, j)) {
                continue;
            }
            fprintf(file, "| `%s` | `true` | ", capability);
            const char *separator = "";
            for (size_t k = j; k < module->function_count; k++) {
                const Function *function = &module->functions[k];
                if (function->capability != nullptr && strcmp(function->capability, capability) == 0) {
                    bool is_method = strchr(function->name, ':') != nullptr;
                    fprintf(file, "%s`%s%s%s`", separator, is_method ? "" : module->name, is_method ? "" : ".",
                            function->name);
                    separator = ", ";
                }
            }
            fputs(" |\n", file);
        }
    }
}

typedef bool (*WriteModule)(FILE *file, const Module *module, Records *records, Error *error);

static bool write_all(FILE *file, const Module *const *modules, size_t count, WriteModule write, Error *error) {
    Arena   arena;
    Records records = { .arena = &arena };
    bool    ok      = arena_create(&arena, 1 << 20) || error_set(error, "no_memory", "describe", "no memory for this");
    for (size_t i = 0; i < count && ok; i++) {
        ok = write(file, modules[i], &records, error);
    }
    arena_destroy(&arena);
    return ok;
}

bool reference_write_markdown(FILE *file, const Module *const *modules, size_t count, Error *error) {
    fputs("# Reference\n\nEvery function that apps can use. [guide.md](guide.md) explains how they work together, and "
          "what there is of Lua itself. Written by `lunette doc reference`.\n\n"
          "- `volume?: number` can be left out. `string[]` is a list, and `string{}` a table with texts as keys. "
          "`number|string` takes both.\n"
          "- **Or `nil` and an error**: the error is a table with `code`, `message`, `op` and `os`. See "
          "[Errors](guide.md#errors).\n"
          "- **Waits**: other tasks run meanwhile. Works only inside of a task: not in `table.sort`, `string.gsub`, a "
          "finalizer, or a file while `require` runs it. See [Tasks](guide.md#tasks).\n"
          "- **Needs**: a capability that app.toml has to list.\n"
          "- Every object also has `close()` and works with `<close>`.\n",
          file);
    write_contents(file, modules, count);
    write_capabilities(file, modules, count);
    return write_all(file, modules, count, write_module, error);
}

// As the language server of Lua writes types
static void write_typed_name(FILE *file, const Parameter *parameter) {
    char      buffer[64];
    Parameter item = parameter_item(parameter);
    if (parameter->kind == VALUE_MAP) {
        fprintf(file, "table<string, %s>", parameter_type_name(&item, buffer));
    } else {
        fputs(parameter_type_name(parameter, buffer), file);
    }
}

static void write_typed_function(FILE *file, const Module *module, const Function *function,
                                 const Signature *signature) {
    fprintf(file, "\n---%s\n%s", function->help, signature->waits ? "---@async\n" : "");
    if (function->capability != nullptr) {
        fprintf(file, "---Needs the capability `%s`.\n", function->capability);
    }
    for (int i = first(signature); i < signature->count; i++) {
        fputs("---@param ", file);
        write_text(file, signature->parameters[i].name);
        fputs(signature->parameters[i].optional ? "? " : " ", file);
        write_typed_name(file, &signature->parameters[i]);
        fputc('\n', file);
    }
    if (signature->is_variadic) {
        fputs("---@param ... any\n", file);
    }
    bool has_value = signature->result.kind != VALUE_NONE;
    if (has_value || signature->can_fail) {
        fputs("---@return ", file);
        if (has_value) {
            write_typed_name(file, &signature->result);
        } else {
            fputs("true", file);
        }
        fputs(signature->can_fail || signature->result.optional ? "?\n" : "\n", file);
    }
    if (signature->can_fail) {
        fputs("---@return Error? error\n", file);
    }
    fprintf(file, "function %s%c", signature->is_method ? signature->parameters[0].type->name : module->name,
            signature->is_method ? ':' : '.');
    write_text(file, signature->name);
    fputc('(', file);
    for (int i = first(signature); i < signature->count; i++) {
        fputs(i > first(signature) ? ", " : "", file);
        write_text(file, signature->parameters[i].name);
    }
    if (signature->is_variadic) {
        fputs(signature->count > first(signature) ? ", ..." : "...", file);
    }
    fputs(") end\n", file);
}

static bool write_typed_module(FILE *file, const Module *module, Records *records, Error *error) {
    fprintf(file, "\n---%s\n%s = {}\n", module->help, module->name);
    for (const ObjectType *const *type = module->types; type != nullptr && *type != nullptr; type++) {
        fprintf(file,
                "\n---@class %s\nlocal %s = {}\n\n---Closes it. Closing it again does nothing.\nfunction "
                "%s:close() end\n",
                (*type)->name, (*type)->name, (*type)->name);
    }
    for (const RecordType *type = module->records; type != nullptr && type->name != nullptr; type++) {
        const Record *record;
        if (!record_parse(module, type, records, &record, error)) {
            return false;
        }
        fprintf(file, "\n---%s\n---@class %s\n", type->help, type->name);
        for (int i = 0; i < record->count; i++) {
            char      buffer[64];
            Parameter item = parameter_item(&record->fields[i]);
            fputs("---@field ", file);
            if (record->fields[i].is_rest) {
                fprintf(file, "[integer] %s\n", parameter_type_name(&item, buffer));
                continue;
            }
            write_text(file, record->fields[i].name);
            fputs(record->fields[i].optional ? "? " : " ", file);
            write_typed_name(file, &record->fields[i]);
            fputc('\n', file);
        }
    }
    for (size_t i = 0; i < module->function_count; i++) {
        Signature signature;
        if (!signature_parse(module, &module->functions[i], records, &signature, error)) {
            return false;
        }
        write_typed_function(file, module, &module->functions[i], &signature);
    }
    return true;
}

bool reference_write_types(FILE *file, const Module *const *modules, size_t count, Error *error) {
    fputs("---@meta\n-- Written by `lunette doc types`\n\n---@class Error\n---@field code string For programs, such as "
          "\"not_found\"\n---@field op string What was tried\n---@field message string\n---@field os integer The "
          "number from Windows, or 0\n",
          file);
    return write_all(file, modules, count, write_typed_module, error);
}
