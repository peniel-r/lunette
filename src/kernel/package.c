#include "kernel/package.h"
#include "kernel/module.h"
#include "platform/file.h"

#include <stdio.h>
#include <tomlc17.h>

constexpr size_t MANIFEST_MAX = 64 << 10;
constexpr size_t SOURCE_MAX   = 4 << 20;
constexpr size_t SOURCES_MAX  = 16 << 20; // All together
constexpr size_t FILES_MAX    = 1'000;
constexpr size_t LETTERS_MAX  = 32; // Of a name

static const char MANIFEST[] = "app.toml", ENTRY[] = "main.lua", ENDING[] = ".lua";

typedef struct {
    Package             *package;
    const Module *const *modules;
    size_t               count;
    const char         **capabilities;
    Error               *error;
} Reading;

static bool no_memory(Error *error) {
    return error_set(error, "no_memory", MANIFEST, "no memory for the app");
}

static bool is_app_name(Text name) {
    bool ok = name.length > 0 && name.length <= LETTERS_MAX && name.data[0] >= 'a' && name.data[0] <= 'z';
    for (size_t i = 0; i < name.length && ok; i++) {
        char c = name.data[i];
        ok     = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
    }
    return ok;
}

static bool read_name(const Reading *reading, Arena *arena, toml_datum_t value) {
    Text name = value.type == TOML_STRING ? (Text){ value.u.str.ptr, (size_t)value.u.str.len } : (Text){};
    if (!is_app_name(name)) {
        return error_set(
            reading->error, "invalid", MANIFEST,
            "(line %d) name must be at most %zu lowercase letters, digits, - and _, and start with a letter",
            value.lineno, LETTERS_MAX);
    }
    char *copy = arena_push(arena, name.length + 1, 1);
    if (copy == nullptr) {
        return no_memory(reading->error);
    }
    memcpy(copy, name.data, name.length);
    reading->package->name = copy;
    return true;
}

// The constant of the module, always the same one for the same capability
static const char *find_capability(const Reading *reading, Text name) {
    for (size_t i = 0; i < reading->count; i++) {
        for (size_t j = 0; j < reading->modules[i]->function_count; j++) {
            const char *capability = reading->modules[i]->functions[j].capability;
            if (capability != nullptr && text_equals(name, capability)) {
                return capability;
            }
        }
    }
    return nullptr;
}

static bool grant(const Reading *reading, Text name, toml_datum_t value) {
    const char *capability = find_capability(reading, name);
    if (capability == nullptr) {
        return error_set(reading->error, "invalid", MANIFEST, "(line %d) there is no capability '%.*s'", value.lineno,
                         (int)name.length, name.data);
    }
    if (value.type != TOML_BOOLEAN) {
        return error_set(reading->error, "invalid", MANIFEST, "(line %d) %s must be true or false", value.lineno,
                         capability);
    }
    Package *package = reading->package;
    bool     add     = value.u.boolean;
    for (size_t i = 0; i < package->capability_count; i++) {
        add = add && package->capabilities[i] != capability;
    }
    if (add) {
        reading->capabilities[package->capability_count++] = capability;
    }
    return true;
}

// `audio.play = true` is a table in a table for TOML. `path` holds the names so far, each with a dot
static bool read_capabilities(const Reading *reading, toml_datum_t table, Text path) {
    for (int i = 0; i < table.u.tab.size; i++) {
        char         name[128];
        size_t       length = (size_t)table.u.tab.len[i];
        toml_datum_t value  = table.u.tab.value[i];
        if (path.length + length + 1 > sizeof(name)) {
            return error_set(reading->error, "invalid", MANIFEST, "(line %d) no capability has such a long name",
                             value.lineno);
        }
        if (path.length > 0) {
            memcpy(name, path.data, path.length);
        }
        memcpy(name + path.length, table.u.tab.key[i], length);
        Text full = { name, path.length + length };
        if (value.type == TOML_TABLE) {
            name[full.length++] = '.';
        }
        if (value.type == TOML_TABLE ? !read_capabilities(reading, value, full) : !grant(reading, full, value)) {
            return false;
        }
    }
    return true;
}

static bool read_table(const Reading *reading, Arena *arena, toml_datum_t table) {
    for (int i = 0; i < table.u.tab.size; i++) {
        Text         key   = { table.u.tab.key[i], (size_t)table.u.tab.len[i] };
        toml_datum_t value = table.u.tab.value[i];
        if (text_equals(key, "name")) {
            if (!read_name(reading, arena, value)) {
                return false;
            }
        } else if (!text_equals(key, "capabilities")) {
            return error_set(reading->error, "invalid", MANIFEST, "(line %d) there is no setting '%.*s'", value.lineno,
                             (int)key.length, key.data);
        } else if (value.type != TOML_TABLE) {
            return error_set(reading->error, "invalid", MANIFEST, "(line %d) capabilities must be a table",
                             value.lineno);
        } else if (!read_capabilities(reading, value, (Text){})) {
            return false;
        }
    }
    return reading->package->name != nullptr || error_set(reading->error, "invalid", MANIFEST, "it needs a name");
}

bool package_read_manifest(Package *package, Arena *arena, Text text, const Module *const *modules, size_t count,
                           Error *error) {
    *package             = (Package){};
    Reading reading      = { .package = package, .modules = modules, .count = count, .error = error };
    size_t  capabilities = 0;
    for (size_t i = 0; i < count; i++) {
        capabilities += modules[i]->function_count;
    }
    reading.capabilities = arena_push(arena, capabilities * sizeof(char *), alignof(char *));
    if (reading.capabilities == nullptr) {
        return no_memory(error);
    }
    package->capabilities = reading.capabilities;
    if (text.length > MANIFEST_MAX) {
        return error_set(error, "too_large", MANIFEST, "it is larger than %zu KB", MANIFEST_MAX / 1024);
    }
    toml_option_t option = toml_default_option();
    option.check_utf8    = true;
    toml_set_option(option);
    toml_result_t result = toml_parse(text.length > 0 ? text.data : "", (int)text.length);
    bool          ok     = result.ok || error_set(error, "invalid", MANIFEST, "%s", result.errmsg);
    ok                   = ok && read_table(&reading, arena, result.toptab);
    toml_free(result);
    return ok;
}

// Without the mark that some editors write at the beginning
static bool read_text(Arena *arena, const char *folder, const char *path, size_t max, Text *text, Error *error) {
    char  *full;
    size_t size = strlen(folder) + strlen(path) + 2;
    if ((full = arena_push(arena, size, 1)) == nullptr) {
        return no_memory(error);
    }
    snprintf(full, size, "%s/%s", folder, path);
    if (!file_read(arena, full, max, text, error)) {
        return false;
    }
    if (text->length >= 3 && memcmp(text->data, "\xEF\xBB\xBF", 3) == 0) {
        *text = (Text){ text->data + 3, text->length - 3 };
    }
    return true;
}

bool package_open(Package *package, Arena *arena, const char *folder, const Module *const *modules, size_t count,
                  Error *error) {
    Text               manifest;
    const char *const *paths;
    size_t             path_count, total = 0;
    *package = (Package){};
    if (!read_text(arena, folder, MANIFEST, MANIFEST_MAX, &manifest, error) ||
        !package_read_manifest(package, arena, manifest, modules, count, error) ||
        !file_find(arena, folder, ENDING, FILES_MAX, &paths, &path_count, error)) {
        return false;
    }
    Source *sources = arena_push(arena, path_count * sizeof(Source), alignof(Source));
    if (sources == nullptr) {
        return no_memory(error);
    }
    for (size_t i = 0; i < path_count; i++) {
        sources[i].path = paths[i];
        if (!read_text(arena, folder, paths[i], SOURCE_MAX, &sources[i].text, error)) {
            return false;
        }
        total += sources[i].text.length;
        if (total > SOURCES_MAX) {
            return error_set(error, "too_large", "read", "%s has more than %zu MB of Lua", folder, SOURCES_MAX >> 20);
        }
    }
    package->sources      = sources;
    package->source_count = path_count;
    return package_find(package, text_of("main")) != nullptr ||
           error_set(error, "not_found", "open", "%s has no %s", folder, ENTRY);
}

static bool is_named(const char *path, Text name) {
    constexpr size_t TAIL = sizeof(ENDING) - 1;
    bool             ok   = strlen(path) == name.length + TAIL; // Every path ends with ENDING
    for (size_t i = 0; i < name.length && ok; i++) {
        ok = path[i] == '/' ? name.data[i] == '.' : path[i] != '.' && path[i] == name.data[i];
    }
    return ok;
}

const Source *package_find(const Package *package, Text name) {
    for (size_t i = 0; i < package->source_count; i++) {
        if (is_named(package->sources[i].path, name)) {
            return &package->sources[i];
        }
    }
    return nullptr;
}
