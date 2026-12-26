#include "store.h"
#include "base/log.h"
#include "base/wide.h"
#include "modules/modules.h"
#include "platform/container.h"
#include "platform/file.h"
#include "platform/hash.h"
#include "run.h"

#include <io.h>
#include <stdio.h>
#include <windows.h>

#include <shlobj.h>

constexpr size_t RESERVE    = 256 << 20;
constexpr size_t FILES_MAX  = 10'000;
constexpr size_t BYTES_MAX  = 1 << 30; // Of all files
constexpr DWORD  PIECE      = 1 << 20;
constexpr size_t NAME_WIDTH = 64; // Of a container

typedef struct {
    Arena          arena;
    Error          error;
    const wchar_t *root; // Of all apps, with \\?\ in front
} Store;

static bool complain(Store *store) {
    char text[sizeof(store->error.message) + 64];
    bool is_known = store->error.code != nullptr;
    snprintf(text, sizeof(text), "%s: %s", is_known ? store->error.op : "store",
             is_known ? store->error.message : "there is no memory for this");
    log_write("lunette", "error", text_of(text));
    return false;
}

static bool fail_os(Store *store, const char *op) {
    return error_set_os(&store->error, op, GetLastError());
}

static bool create_folder(Store *store, const wchar_t *path) {
    return CreateDirectoryW(path, nullptr) || GetLastError() == ERROR_ALREADY_EXISTS || fail_os(store, "create");
}

static bool store_open(Store *store) {
    wchar_t *local = nullptr;
    *store         = (Store){};
    if (!arena_create(&store->arena, RESERVE)) {
        return false;
    }
    HRESULT result = SHGetKnownFolderPath(&FOLDERID_LocalAppData, KF_FLAG_DONT_VERIFY, nullptr, &local);
    if (SUCCEEDED(result)) {
        bool is_share = local[0] == L'\\' && local[1] == L'\\';
        store->root   = wide_format(
            &store->arena, is_share ? L"\\\\?\\UNC%ls\\Lunette Apps" : L"\\\\?\\%ls\\Lunette Apps", local + is_share);
    } else {
        error_set_os(&store->error, "open", (uint32_t)result);
    }
    CoTaskMemFree(local);
    return store->root != nullptr && create_folder(store, store->root);
}

static void store_close(Store *store) {
    arena_destroy(&store->arena);
}

// `name` is nothing but letters, digits, - and _, and # for those that are not installed
static wchar_t *place_of(Store *store, const char *name, const wchar_t *part) {
    return wide_format(&store->arena, L"%ls\\%hs%ls%ls", store->root, name, part[0] != 0 ? L"\\" : L"", part);
}

static const char *plain(Store *store, const wchar_t *path) {
    return path != nullptr ? path_plain(&store->arena, path).data : nullptr;
}

static bool exists(const wchar_t *path) {
    return path != nullptr && GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

// A folder with all that is in it. Links go away, and what they lead to stays
static bool remove_tree(Store *store, const wchar_t *path) {
    WIN32_FIND_DATAW data;
    size_t           mark = store->arena.used;
    wchar_t         *all  = wide_format(&store->arena, L"%ls\\*", path);
    HANDLE           find = all != nullptr ? FindFirstFileW(all, &data) : INVALID_HANDLE_VALUE;
    bool             ok   = true;
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(data.cFileName, L".") == 0 || wcscmp(data.cFileName, L"..") == 0) {
                continue;
            }
            wchar_t *one       = wide_format(&store->arena, L"%ls\\%ls", path, data.cFileName);
            bool     is_folder = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            bool     is_link   = (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
            if (one != nullptr && (data.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0) {
                SetFileAttributesW(one, FILE_ATTRIBUTE_NORMAL);
            }
            ok = one != nullptr &&
                 (is_folder && !is_link ? remove_tree(store, one)
                  : is_folder           ? RemoveDirectoryW(one)
                                        : DeleteFileW(one)) &&
                 ok;
        } while (FindNextFileW(find, &data));
        FindClose(find);
    }
    arena_reset(&store->arena, mark);
    return (RemoveDirectoryW(path) || GetLastError() == ERROR_FILE_NOT_FOUND ||
            GetLastError() == ERROR_PATH_NOT_FOUND) &&
           ok;
}

// ---- The files of an app

typedef struct {
    char   hash[HASH_TEXT];
    size_t count;
    size_t size;
} Contents;

static wchar_t *file_in(Store *store, const char *folder, const char *path, const wchar_t *format) {
    const wchar_t *wide = wide_from(&store->arena, text_of(folder), &store->error);
    const wchar_t *name = wide_from(&store->arena, text_of(path), &store->error);
    wchar_t       *full = wide != nullptr && name != nullptr ? wide_format(&store->arena, format, wide, name) : nullptr;
    for (wchar_t *c = full; c != nullptr && *c != 0; c++) {
        *c = *c == L'/' ? L'\\' : *c;
    }
    return full;
}

// Reads a file into the hash, and into another file if there is one
static bool read_file(Store *store, HANDLE from, HANDLE to, char *buffer, Hash *hash, Contents *contents) {
    for (;;) {
        DWORD count = 0, written = 0;
        if (!ReadFile(from, buffer, PIECE, &count, nullptr)) {
            return fail_os(store, "read");
        }
        if (count == 0) {
            return true;
        }
        contents->size += count;
        if (contents->size > BYTES_MAX) {
            return error_set(&store->error, "too_large", "read", "the app has more than %zu MB", BYTES_MAX >> 20);
        }
        hash_add(hash, buffer, count);
        if (to != nullptr && (!WriteFile(to, buffer, count, &written, nullptr) || written != count)) {
            return fail_os(store, "write");
        }
    }
}

static bool create_parents(Store *store, wchar_t *path, size_t start) {
    for (wchar_t *c = path + start; *c != 0; c++) {
        if (*c == L'\\') {
            *c      = 0;
            bool ok = create_folder(store, path);
            *c      = L'\\';
            if (!ok) {
                return false;
            }
        }
    }
    return true;
}

// All files, by their paths in order, each with its length in front, so that no two apps have the same bytes. From
// termica. With `target`, copies them there. Leaves out what starts with a dot, and links
static bool read_contents(Store *store, const char *folder, const wchar_t *target, Contents *contents) {
    const char *const *paths;
    Hash               hash;
    *contents     = (Contents){};
    size_t mark   = store->arena.used;
    char  *buffer = arena_push(&store->arena, PIECE, 1);
    bool   ok =
        buffer != nullptr && file_find(&store->arena, folder, "", FILES_MAX, &paths, &contents->count, &store->error);
    hash_begin(&hash);
    for (size_t i = 0; i < contents->count && ok; i++) {
        size_t   each   = store->arena.used;
        size_t   before = contents->size;
        uint64_t length = strlen(paths[i]);
        hash_add(&hash, &length, sizeof(length));
        hash_add(&hash, paths[i], length);
        wchar_t *from_path = file_in(store, folder, paths[i], L"\\\\?\\%ls\\%ls");
        wchar_t *to_path   = nullptr;
        if (target != nullptr) {
            const char *plain_target = plain(store, target);
            to_path = plain_target != nullptr ? file_in(store, plain_target, paths[i], L"\\\\?\\%ls\\%ls") : nullptr;
        }
        ok          = from_path != nullptr &&
                      (target == nullptr || (to_path != nullptr && create_parents(store, to_path, wcslen(target) + 1)));
        HANDLE from = ok ? CreateFileW(from_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                                       OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr)
                         : INVALID_HANDLE_VALUE;
        HANDLE to   = from != INVALID_HANDLE_VALUE && target != nullptr
                          ? CreateFileW(to_path, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)
                          : nullptr;
        if (ok && (from == INVALID_HANDLE_VALUE || to == INVALID_HANDLE_VALUE)) {
            ok = fail_os(store, "open");
        }
        ok            = ok && read_file(store, from, to, buffer, &hash, contents);
        uint64_t size = contents->size - before;
        hash_add(&hash, &size, sizeof(size));
        if (from != INVALID_HANDLE_VALUE) {
            CloseHandle(from);
        }
        if (to != nullptr && to != INVALID_HANDLE_VALUE) {
            CloseHandle(to);
        }
        arena_reset(&store->arena, each);
    }
    bool hashed = hash_end(&hash, contents->hash);
    arena_reset(&store->arena, mark);
    return ok && (hashed || error_set(&store->error, "failed", "check", "Windows cannot compute a SHA-256"));
}

// Without one, an empty text
static void read_pin(Store *store, const char *name, char pin[static HASH_TEXT]) {
    const char *path = plain(store, place_of(store, name, L"pin"));
    Text        text = {};
    Error       ignored;
    pin[0] = 0;
    if (path != nullptr && file_read(&store->arena, path, HASH_TEXT, &text, &ignored) && text.length == HASH_TEXT - 1) {
        memcpy(pin, text.data, HASH_TEXT - 1);
        pin[HASH_TEXT - 1] = 0;
    }
}

static bool write_pin(Store *store, const char *name, const char *pin) {
    const wchar_t *path    = place_of(store, name, L"pin");
    HANDLE         file    = path != nullptr ? CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr)
                                             : INVALID_HANDLE_VALUE;
    DWORD          written = 0;
    bool           ok      = file != INVALID_HANDLE_VALUE && WriteFile(file, pin, HASH_TEXT - 1, &written, nullptr);
    if (!ok) {
        fail_os(store, "write");
    }
    if (file != INVALID_HANDLE_VALUE) {
        CloseHandle(file);
    }
    return ok;
}

// ---- What the user sees before installing

// Text of the app, which must not be able to change what is on the screen: no control characters, and nothing that
// turns the direction of the text
static void print_text(Text text) {
    for (size_t i = 0; i < text.length; i++) {
        const unsigned char *c    = (const unsigned char *)text.data + i;
        size_t               left = text.length - i;
        if (*c < 0x20 || *c == 0x7F || (*c == 0xC2 && left > 1 && c[1] < 0xA0)) {
            putchar('?');
        } else if (*c == 0xE2 && left > 2 &&
                   ((c[1] == 0x80 && ((c[2] >= 0x8E && c[2] <= 0x8F) || (c[2] >= 0xA8 && c[2] <= 0xAE))) ||
                    (c[1] == 0x81 && c[2] >= 0xA6 && c[2] <= 0xA9))) {
            putchar('?');
            i += 2;
        } else {
            putchar(*c);
        }
    }
}

static bool is_shell(Text program) {
    static const char *const SHELLS[] = { "cmd",      "powershell", "pwsh",    "wscript", "cscript", "mshta",
                                          "rundll32", "wsl",        "bash",    "python",  "py",      "node",
                                          "reg",      "schtasks",   "msiexec", "conhost" };
    const char              *name     = program.data;
    for (size_t i = 0; i < program.length; i++) {
        name = program.data[i] == '/' || program.data[i] == '\\' ? program.data + i + 1 : name;
    }
    for (size_t i = 0; i < sizeof(SHELLS) / sizeof(SHELLS[0]); i++) {
        size_t length = strlen(SHELLS[i]);
        if (_strnicmp(name, SHELLS[i], length) == 0 && (name[length] == 0 || _stricmp(name + length, ".exe") == 0)) {
            return true;
        }
    }
    return false;
}

// Whether it leads to everything else: programs that run others, or files that Windows starts
static bool is_everything(const Grant *grant) {
    bool is_run = strcmp(grant->capability, "process.run") == 0, is_write = strcmp(grant->capability, "fs.write") == 0;
    bool found = (is_run || is_write) && grant->is_all;
    for (size_t i = 0; i < grant->count && !found; i++) {
        Text value = grant->values[i];
        found      = is_run ? is_shell(value) : is_write && (value.length <= 3 || text_equals(value, "home"));
    }
    return found;
}

static bool is_same_grant(const Grant *a, const Grant *b) {
    bool same = strcmp(a->capability, b->capability) == 0 && a->is_all == b->is_all && a->count == b->count;
    for (size_t i = 0; i < a->count && same; i++) {
        same = text_same(a->values[i], b->values[i]);
    }
    return same;
}

static void print_package(const Package *package, const Package *old, const Contents *contents) {
    printf("%s, %zu %s with %zu KB\nSHA-256 %s\n", package->name, contents->count,
           contents->count == 1 ? "file" : "files", (contents->size + 1023) / 1024, contents->hash);
    printf(package->grant_count == 0 ? "It may do nothing outside of its container.\n" : "It may use:\n");
    bool everything = false;
    for (size_t i = 0; i < package->grant_count; i++) {
        const Grant *grant  = &package->grants[i];
        bool         is_new = old != nullptr;
        for (size_t j = 0; old != nullptr && j < old->grant_count; j++) {
            is_new = is_new && !is_same_grant(grant, &old->grants[j]);
        }
        printf("  %s", grant->capability);
        for (size_t j = 0; j < grant->count; j++) {
            printf(j == 0 ? ": " : ", ");
            print_text(grant->values[j]);
        }
        puts(is_new ? "   (new)" : "");
        everything = everything || is_everything(grant);
    }
    if (everything) {
        puts("With this it can do everything that you can. Its container does not change that.");
    }
}

static bool ask(const char *question, bool is_agreed) {
    char answer[16] = "";
    if (is_agreed) {
        return true;
    }
    if (!_isatty(_fileno(stdin))) {
        fputs("lunette: nobody is there to agree. --yes does it\n", stderr);
        return false;
    }
    printf("%s [y/N] ", question);
    fflush(stdout);
    return fgets(answer, sizeof(answer), stdin) != nullptr && (answer[0] == 'y' || answer[0] == 'Y');
}

// ---- Commands

static bool open_package(Store *store, Package *package, const char *folder) {
    return folder != nullptr && package_open(package, &store->arena, folder, MODULES, MODULE_COUNT, &store->error);
}

// `pin` is that of the files until now. If something fails, they stay
static bool replace(Store *store, const char *name, const Contents *contents, const char *pin) {
    const wchar_t *app = place_of(store, name, L"app"), *new = place_of(store, name, L"new"),
                  *old = place_of(store, name, L"old");
    if (app == nullptr || new == nullptr || old == nullptr) {
        return false;
    }
    bool is_update = exists(app);
    if (is_update && !MoveFileExW(app, old, 0)) {
        return fail_os(store, "replace");
    }
    if (!write_pin(store, name, contents->hash) || !(MoveFileExW(new, app, 0) || fail_os(store, "replace"))) {
        Error error = store->error;
        if (is_update) {
            MoveFileExW(old, app, 0);
            if (pin[0] != 0) {
                write_pin(store, name, pin);
            }
        }
        store->error = error;
        return false;
    }
    remove_tree(store, old); // If this fails, the next time does it
    return true;
}

static bool install(Store *store, const char *folder, bool is_agreed) {
    Package     package, copy, old;
    Contents    contents, before = {};
    const char *full = nullptr;
    if (!open_package(store, &package, folder) || (full = package.folder) == nullptr) {
        return complain(store);
    }
    const char    *name = package.name;
    const wchar_t *home = place_of(store, name, L""), *new = place_of(store, name, L"new"),
                  *app = place_of(store, name, L"app"), *rest = place_of(store, name, L"old");
    if (home == nullptr || new == nullptr || app == nullptr || rest == nullptr) {
        return complain(store);
    }
    bool is_update = exists(app);
    if (!create_folder(store, home) || !remove_tree(store, new) || !remove_tree(store, rest) ||
        !create_folder(store, new) || !read_contents(store, full, new, &contents) ||
        !open_package(store, &copy, plain(store, new))) { // What is shown is what will run
        complain(store);
        remove_tree(store, new);
        return false;
    }
    char pin[HASH_TEXT];
    read_pin(store, name, pin);
    bool is_intact =
        is_update && read_contents(store, plain(store, app), nullptr, &before) && strcmp(before.hash, pin) == 0;
    if (is_intact && strcmp(pin, contents.hash) == 0) {
        printf("%s is installed already, with the same files\n", name);
        remove_tree(store, new);
        return true;
    }
    Error ignored = store->error;
    bool  has_old = is_intact && open_package(store, &old, plain(store, app));
    store->error  = ignored;
    print_package(&copy, has_old ? &old : nullptr, &contents);
    if (!ask(is_update ? "Replace the app that is installed with this name? Its data stays." : "Install it?",
             is_agreed) ||
        !replace(store, name, &contents, pin)) {
        bool is_error = store->error.code != nullptr;
        remove_tree(store, new);
        if (!is_update) {
            RemoveDirectoryW(home); // Unless there is something in it
        }
        return is_error ? complain(store) : false;
    }
    printf("%s is installed. lunette start %s\n", name, name);
    return true;
}

bool store_install(const char *folder, bool is_agreed) {
    Store store;
    bool  ok = store_open(&store) ? install(&store, folder, is_agreed) : complain(&store);
    store_close(&store);
    return ok;
}

static bool is_installed(Store *store, const char *name) {
    bool ok = name[0] >= 'a' && name[0] <= 'z' &&
              strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789-_") == strlen(name) && strlen(name) < NAME_WIDTH &&
              exists(place_of(store, name, L"app"));
    return ok || error_set(&store->error, "not_found", "start", "no app with this name is installed");
}

static bool run_at(Store *store, const char *name, const char *folder, const char *const *arguments, int count) {
    const wchar_t *home = place_of(store, name, L""), *data = place_of(store, name, L"data");
    const wchar_t *container = wide_format(&store->arena, L"Lunette.%hs", name);
    const char    *plain_data;
    if (home == nullptr || data == nullptr || container == nullptr || (plain_data = plain(store, data)) == nullptr ||
        !create_folder(store, home) || !create_folder(store, data)) {
        return complain(store);
    }
    return run_isolated(&(Isolation){ .folder = folder, .data = plain_data, .container = container }, arguments, count);
}

bool store_start(const char *name, const char *const *arguments, int count) {
    Store    store;
    Contents contents;
    char     pin[HASH_TEXT];
    bool     ok = store_open(&store) && is_installed(&store, name);
    if (ok) {
        const char *app = plain(&store, place_of(&store, name, L"app"));
        read_pin(&store, name, pin);
        ok = app != nullptr && read_contents(&store, app, nullptr, &contents) &&
             (strcmp(pin, contents.hash) == 0 || error_set(&store.error, "changed", "start",
                                                           "the files of %s are not those that were installed. "
                                                           "Install it again",
                                                           name));
        if (ok) {
            ok = run_at(&store, name, app, arguments, count);
            store_close(&store);
            return ok;
        }
    }
    complain(&store);
    store_close(&store);
    return false;
}

bool store_try(const char *folder, const char *const *arguments, int count) {
    Store       store;
    char        name[24];
    const char *full = store_open(&store) ? file_full_path(&store.arena, folder, &store.error) : nullptr;
    bool        ok   = full != nullptr;
    if (ok) {
        uint64_t hash = 0xCBF29CE484222325; // FNV-1a. It only has to differ from folder to folder
        for (const char *c = full; *c != 0; c++) {
            unsigned char letter = (unsigned char)(*c >= 'A' && *c <= 'Z' ? *c + 32 : *c);
            hash                 = (hash ^ letter) * 0x100000001B3;
        }
        snprintf(name, sizeof(name), "#%016llx", (unsigned long long)hash);
        ok = run_at(&store, name, full, arguments, count);
    } else {
        complain(&store);
    }
    store_close(&store);
    return ok;
}

bool store_list(void) {
    Store            store;
    WIN32_FIND_DATAW data;
    if (!store_open(&store)) {
        complain(&store);
        store_close(&store);
        return false;
    }
    const wchar_t *all  = wide_format(&store.arena, L"%ls\\*", store.root);
    HANDLE         find = all != nullptr ? FindFirstFileW(all, &data) : INVALID_HANDLE_VALUE;
    for (BOOL more = find != INVALID_HANDLE_VALUE; more; more = FindNextFileW(find, &data)) {
        Text name = wide_to_text(&store.arena, data.cFileName, wcslen(data.cFileName));
        if (name.data != nullptr && is_installed(&store, name.data)) {
            char pin[HASH_TEXT];
            read_pin(&store, name.data, pin);
            printf("%-32s %.16s\n", name.data, pin);
        }
    }
    if (find != INVALID_HANDLE_VALUE) {
        FindClose(find);
    }
    store_close(&store);
    return true;
}

bool store_uninstall(const char *name, bool is_agreed) {
    Store store;
    bool  ok = store_open(&store) && is_installed(&store, name);
    if (!ok) {
        complain(&store);
    } else if (ask("Delete the app and its data?", is_agreed)) {
        const wchar_t *home      = place_of(&store, name, L"");
        const wchar_t *container = wide_format(&store.arena, L"Lunette.%hs", name);
        ok = home != nullptr && container != nullptr && remove_tree(&store, home) && container_forget(container);
        if (!ok) {
            error_set(&store.error, "busy", "uninstall", "some files are left. Perhaps the app still runs");
            complain(&store);
        }
    } else {
        ok = false;
    }
    store_close(&store);
    return ok;
}
