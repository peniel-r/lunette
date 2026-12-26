// The documentation: the reference is complete, and what the guide says about code is true
#include "kernel/reference.h"
#include "modules/modules.h"
#include "run.h"
#include "test.h"

#include <stdlib.h>
#include <string.h>
#include <windows.h>

static const char GUIDE[] = {
#embed "../docs/guide.md" suffix(, 0)
};

static char g_folder[600];

static const char *place(const char *name) {
    static char path[800];
    snprintf(path, sizeof(path), "%s/%s", g_folder, name);
    return path;
}

static bool write_file(const char *name, const char *text, size_t length) {
    FILE *file = fopen(place(name), "wb");
    bool  ok   = file != nullptr && fwrite(text, 1, length, file) == length;
    return file != nullptr && fclose(file) == 0 && ok;
}

static bool is_word(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

// ---- The reference

static char *read_reference(void) {
    Error error = {};
    FILE *file  = fopen(place("reference.md"), "w+b");
    char *text  = calloc(1, 1 << 20);
    if (file == nullptr || text == nullptr || !reference_write_markdown(file, MODULES, MODULE_COUNT, &error)) {
        return nullptr;
    }
    rewind(file);
    fread(text, 1, (1 << 20) - 1, file);
    fclose(file);
    return text;
}

static void check_reference(const char *text) {
    char        wanted[200];
    const char *missing = nullptr;
    for (size_t i = 0; i < MODULE_COUNT && missing == nullptr; i++) {
        snprintf(wanted, sizeof(wanted), "- [`%s`](#%s): ", MODULES[i]->name, MODULES[i]->name);
        missing = strstr(text, wanted) == nullptr ? MODULES[i]->name : nullptr;
    }
    check(missing == nullptr, "the reference begins with all modules", missing);
    missing = nullptr;
    for (size_t i = 0; i < MODULE_COUNT && missing == nullptr; i++) {
        for (const Scope *scope = MODULES[i]->scopes; scope != nullptr && scope->name != nullptr; scope++) {
            snprintf(wanted, sizeof(wanted), "\n| `%s` | a list of ", scope->name);
            missing = strstr(text, wanted) == nullptr ? scope->name : missing;
        }
        for (size_t j = 0; j < MODULES[i]->function_count; j++) {
            const char *capability = MODULES[i]->functions[j].capability;
            snprintf(wanted, sizeof(wanted), "\n| `%s` | ", capability != nullptr ? capability : "");
            const char *row = capability != nullptr ? strstr(text, wanted) : text;
            missing = row == nullptr || (row != text && strstr(row + 1, wanted) != nullptr) ? capability : missing;
        }
    }
    check(missing == nullptr, "the reference has each capability once", missing);
}

// ---- The guide

// Gives the next block of code in `language`, and moves `from` behind it
static Text next_block(const char **from, const char *language) {
    char start[32];
    snprintf(start, sizeof(start), "\n```%s\n", language);
    const char *found = strstr(*from, start);
    const char *text  = found != nullptr ? found + strlen(start) : nullptr;
    const char *end   = text != nullptr ? strstr(text, "\n```") : nullptr;
    if (end == nullptr) {
        return (Text){};
    }
    *from = end + 4;
    return (Text){ text, (size_t)(end - text) + 1 };
}

static bool has_function(const Module *module, const char *name, size_t length) {
    bool found = false;
    for (size_t i = 0; i < module->function_count && !found; i++) {
        found = strncmp(module->functions[i].name, name, length) == 0 && module->functions[i].name[length] == 0;
    }
    for (const Scope *scope = module->scopes; scope != nullptr && scope->name != nullptr && !found; scope++) {
        const char *part = strchr(scope->name, '.') + 1;
        found            = strncmp(part, name, length) == 0 && part[length] == 0;
    }
    for (size_t i = 0; i < module->function_count && !found; i++) {
        const char *part = module->functions[i].capability;
        part             = part != nullptr ? strchr(part, '.') + 1 : "";
        found            = strncmp(part, name, length) == 0 && part[length] == 0;
    }
    return found;
}

// `fs.raed`, also outside of the blocks
static void check_names(void) {
    static char wrong[100];
    int         count = 0;
    for (const char *dot = strchr(GUIDE, '.'); dot != nullptr && wrong[0] == 0; dot = strchr(dot + 1, '.')) {
        const char *start = dot, *end = dot + 1;
        while (start > GUIDE && is_word(start[-1])) {
            start--;
        }
        while (is_word(*end)) {
            end++;
        }
        bool is_code = start > GUIDE && strchr("` (={,\n", start[-1]) != nullptr && end > dot + 1 && *end != '.' &&
                       strncmp(end, ".lua", 4) != 0;
        for (size_t i = 0; i < MODULE_COUNT && is_code; i++) {
            const char *name = MODULES[i]->name;
            if (strncmp(start, name, (size_t)(dot - start)) == 0 && name[dot - start] == 0) {
                count++;
                if (!has_function(MODULES[i], dot + 1, (size_t)(end - dot - 1))) {
                    snprintf(wrong, sizeof(wrong), "%.*s", (int)(end - start), start);
                }
            }
        }
    }
    check(wrong[0] == 0 && count > 50, "the guide names only functions that exist", wrong[0] != 0 ? wrong : "too few");
}

static void check_blocks(void) {
    const char *from     = GUIDE;
    Text        manifest = next_block(&from, "toml");
    bool        ok       = manifest.data != nullptr && write_file("app.toml", manifest.data, manifest.length) &&
                           write_file("main.lua", "", 0);
    int         count    = 0;
    from                 = GUIDE;
    for (Text block; ok && (block = next_block(&from, "lua")).data != nullptr; count++) {
        char name[32];
        int  line = 1;
        for (const char *c = GUIDE; c < block.data; c++) {
            line += *c == '\n';
        }
        snprintf(name, sizeof(name), "line_%d.lua", line); // Of the guide, for the message
        ok = write_file(name, block.data, block.length);
    }
    check(ok && count > 10, "the guide has code", "there is none, or it cannot be written");
    check(ok && run_check(g_folder), "the code in the guide is right", "see above");
}

static void remove_files(void) {
    WIN32_FIND_DATAA data;
    HANDLE           find = FindFirstFileA(place("*.*"), &data);
    for (BOOL more = find != INVALID_HANDLE_VALUE; more; more = FindNextFileA(find, &data)) {
        DeleteFileA(place(data.cFileName));
    }
    FindClose(find);
    RemoveDirectoryA(g_folder);
}

int main(void) {
    char temp[300];
    GetTempPathA(sizeof(temp), temp);
    snprintf(g_folder, sizeof(g_folder), "%slunette-docs-%lu", temp, GetCurrentProcessId());
    CreateDirectoryA(g_folder, nullptr);
    char *reference = read_reference();
    check(reference != nullptr, "the reference can be written", "it cannot");
    if (reference != nullptr) {
        check_reference(reference);
    }
    free(reference);
    check_names();
    check_blocks();
    remove_files();
    return test_end();
}