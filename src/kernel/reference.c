#include "kernel/reference.h"

static void write_text(FILE *file, Text text) {
    fwrite(text.data, 1, text.length, file);
}

// The first parameter that is written down: `self` is not
static int first(const Signature *signature) {
    return signature->is_method ? 1 : 0;
}

static void write_result(FILE *file, const Signature *signature) {
    bool has_value = signature->result.kind != VALUE_NONE;
    if (has_value || signature->can_fail) {
        fprintf(file, " → `%s%s`%s", has_value ? parameter_type_name(&signature->result) : "true",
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
        const Parameter *parameter = &signature->parameters[i];
        fputs(i > first(signature) ? ", " : "", file);
        write_text(file, parameter->name);
        fprintf(file, "%s: %s", parameter->optional ? "?" : "", parameter_type_name(parameter));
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

bool reference_write_markdown(FILE *file, const Module *const *modules, size_t count, Error *error) {
    fputs("# Reference\n\nWritten by `lunette doc reference`. Every object also has `close()` and works with "
          "`<close>`. A function that waits lets other tasks run meanwhile, and works only inside of a task: not in "
          "`table.sort`, `string.gsub`, a finalizer, or a file while `require` runs it.\n",
          file);
    for (size_t i = 0; i < count; i++) {
        fprintf(file, "\n## %s\n\n%s\n", modules[i]->name, modules[i]->help);
        for (size_t j = 0; j < modules[i]->function_count; j++) {
            Signature signature;
            if (!signature_parse(modules[i], &modules[i]->functions[j], &signature, error)) {
                return false;
            }
            write_function(file, modules[i], &modules[i]->functions[j], &signature);
        }
    }
    return true;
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
        fprintf(file, "%s %s\n", signature->parameters[i].optional ? "?" : "",
                parameter_type_name(&signature->parameters[i]));
    }
    if (signature->is_variadic) {
        fputs("---@param ... any\n", file);
    }
    bool has_value = signature->result.kind != VALUE_NONE;
    if (has_value || signature->can_fail) {
        fprintf(file, "---@return %s%s\n", has_value ? parameter_type_name(&signature->result) : "true",
                signature->can_fail || signature->result.optional ? "?" : "");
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

bool reference_write_types(FILE *file, const Module *const *modules, size_t count, Error *error) {
    fputs("---@meta\n-- Written by `lunette doc types`\n\n---@class Error\n---@field code string For programs, such as "
          "\"not_found\"\n---@field op string What was tried\n---@field message string\n---@field os integer The "
          "number from Windows, or 0\n",
          file);
    for (size_t i = 0; i < count; i++) {
        fprintf(file, "\n---%s\n%s = {}\n", modules[i]->help, modules[i]->name);
        for (const ObjectType *const *type = modules[i]->types; type != nullptr && *type != nullptr; type++) {
            fprintf(file,
                    "\n---@class %s\nlocal %s = {}\n\n---Closes it. Closing it again does nothing.\nfunction "
                    "%s:close() end\n",
                    (*type)->name, (*type)->name, (*type)->name);
        }
        for (size_t j = 0; j < modules[i]->function_count; j++) {
            Signature signature;
            if (!signature_parse(modules[i], &modules[i]->functions[j], &signature, error)) {
                return false;
            }
            write_typed_function(file, modules[i], &modules[i]->functions[j], &signature);
        }
    }
    return true;
}
