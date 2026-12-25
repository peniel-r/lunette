#include "platform/file.h"
#include "base/wide.h"

#include <stdio.h>
#include <stdlib.h>
#include <windows.h>

constexpr int DEPTH_MAX = 16;

static bool no_memory(Error *error) {
    return error_set(error, "no_memory", "read", "no memory for the files");
}

static bool fail(Error *error, const char *op, const char *path, uint32_t os) {
    Error reason = {};
    error_set_os(&reason, op, os);
    error_set(error, reason.code, op, "%s: %s", path, reason.message);
    error->os = os;
    return false;
}

const char *file_full_path(Arena *arena, const char *path, Error *error) {
    const wchar_t *wide   = wide_from(arena, text_of(path), error);
    DWORD          length = wide != nullptr ? GetFullPathNameW(wide, 0, nullptr, nullptr) : 0;
    if (length == 0) {
        return wide != nullptr ? (fail(error, "open", path, GetLastError()), nullptr) : nullptr;
    }
    wchar_t *full = arena_push(arena, length * sizeof(wchar_t), alignof(wchar_t));
    Text     text = {};
    if (full != nullptr) {
        length = GetFullPathNameW(wide, length, full, nullptr); // Now without the zero
        text   = wide_to_text(arena, full, length);
    }
    if (text.data == nullptr) {
        no_memory(error);
    }
    return text.data;
}

bool file_read(Arena *arena, const char *path, size_t max, Text *text, Error *error) {
    size_t         mark = arena->used;
    const wchar_t *wide = wide_from(arena, text_of(path), error);
    *text               = (Text){};
    if (wide == nullptr) {
        return false;
    }
    HANDLE file = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD  os   = GetLastError();
    arena_reset(arena, mark);
    if (file == INVALID_HANDLE_VALUE) {
        return fail(error, "open", path, os);
    }
    LARGE_INTEGER size;
    DWORD         done = 0;
    bool          ok   = GetFileSizeEx(file, &size) || fail(error, "read", path, GetLastError());
    if (ok && (uint64_t)size.QuadPart > (max < MAXDWORD ? max : MAXDWORD)) {
        ok = error_set(error, "too_large", "read", "%s: it is larger than %zu KB", path, max / 1024);
    }
    if (ok) {
        char *data = arena_push(arena, (size_t)size.QuadPart, 1);
        ok         = data != nullptr || no_memory(error);
        ok = ok &&
             (ReadFile(file, data, (DWORD)size.QuadPart, &done, nullptr) || fail(error, "read", path, GetLastError()));
        *text = ok ? (Text){ data, done } : (Text){}; // Shorter if somebody else cut the file in the meantime
    }
    CloseHandle(file);
    return ok;
}

typedef struct {
    Arena       *arena;
    const char  *folder, *ending;
    const char **paths;
    size_t       count, max;
    Error       *error;
} Search;

static bool ends_with(const char *text, const char *ending) {
    size_t length = strlen(text), tail = strlen(ending);
    return length > tail && strcmp(text + length - tail, ending) == 0;
}

static bool search(Search *all, const char *below, int depth);

static bool add(Search *all, const char *below, const WIN32_FIND_DATAW *data, int depth) {
    // Files in OneDrive are reparse points as well, but not links
    bool is_link =
        (data->dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && IsReparseTagNameSurrogate(data->dwReserved0);
    bool is_folder = (data->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (data->cFileName[0] == L'.' || is_link) {
        return true;
    }
    char name[MAX_PATH * 3]; // Three bytes for each UTF-16 unit at most
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, data->cFileName, -1, name, sizeof(name), nullptr, nullptr) ==
        0) {
        return error_set(all->error, "invalid", "find", "%s/%s has a file whose name is not valid text", all->folder,
                         below);
    }
    if (!is_folder && !ends_with(name, all->ending)) {
        return true;
    }
    size_t size = strlen(below) + strlen(name) + 2;
    char  *path = arena_push(all->arena, size, 1);
    if (path == nullptr) {
        return no_memory(all->error);
    }
    snprintf(path, size, "%s%s%s", below, name, is_folder ? "/" : "");
    if (is_folder) {
        return search(all, path, depth + 1);
    }
    if (all->count == all->max) {
        return error_set(all->error, "too_large", "find", "%s has more than %zu files that end with %s", all->folder,
                         all->max, all->ending);
    }
    all->paths[all->count++] = path;
    return true;
}

// `below` is empty or ends with a slash
static bool search(Search *all, const char *below, int depth) {
    if (depth > DEPTH_MAX) {
        return error_set(all->error, "too_large", "find", "%s/%s is more than %d folders deep", all->folder, below,
                         DEPTH_MAX);
    }
    WIN32_FIND_DATAW data;
    size_t           mark    = all->arena->used;
    size_t           size    = strlen(all->folder) + strlen(below) + 3;
    char            *pattern = arena_push(all->arena, size, 1);
    if (pattern == nullptr) {
        return no_memory(all->error);
    }
    snprintf(pattern, size, "%s/%s*", all->folder, below);
    const wchar_t *wide = wide_from(all->arena, text_of(pattern), all->error);
    if (wide == nullptr) {
        return false;
    }
    HANDLE find = FindFirstFileW(wide, &data);
    DWORD  os   = GetLastError();
    if (find == INVALID_HANDLE_VALUE) {
        fail(all->error, "find", pattern, os);
        arena_reset(all->arena, mark);
        return false;
    }
    arena_reset(all->arena, mark);
    bool ok;
    do {
        ok = add(all, below, &data, depth);
    } while (ok && FindNextFileW(find, &data));
    os = GetLastError();
    FindClose(find);
    return ok && (os == ERROR_NO_MORE_FILES || fail(all->error, "find", all->folder, os));
}

static int compare(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

bool file_find(Arena *arena, const char *folder, const char *ending, size_t max, const char *const **paths,
               size_t *count, Error *error) {
    Search all = { .arena = arena, .folder = folder, .ending = ending, .max = max, .error = error };
    all.paths  = arena_push(arena, max * sizeof(char *), alignof(char *));
    if (all.paths == nullptr) {
        return no_memory(error);
    }
    if (!search(&all, "", 0)) {
        return false;
    }
    qsort(all.paths, all.count, sizeof(char *), compare);
    *paths = all.paths;
    *count = all.count;
    return true;
}
