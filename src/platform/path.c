#include "platform/path.h"
#include "base/wide.h"

#include <windows.h>

#include <shlobj.h>

constexpr size_t PATH_LENGTH_MAX = 4'000; // Of UTF-8. Windows has 32,767 in all, and the folder comes in front

typedef enum { ROOT_KNOWN, ROOT_APP, ROOT_DATA, ROOT_TEMP } RootKind;

// Their numbers are from KnownFolders.h. Written down here, so that no further library is needed
static const struct {
    const char *name;
    RootKind    kind;
    GUID        id;
} ROOTS[] = {
    { "app", ROOT_APP, {} },
    { "data", ROOT_DATA, { 0xF1B32785, 0x6FBA, 0x4FCF, { 0x9D, 0x55, 0x7B, 0x8E, 0x7F, 0x15, 0x70, 0x91 } } },
    { "temp", ROOT_TEMP, {} },
    { "home", ROOT_KNOWN, { 0x5E6C858F, 0x0E22, 0x4760, { 0x9A, 0xFE, 0xEA, 0x33, 0x17, 0xB6, 0x71, 0x73 } } },
    { "desktop", ROOT_KNOWN, { 0xB4BFCC3A, 0xDB2C, 0x424C, { 0xB0, 0x29, 0x7F, 0xE9, 0x9A, 0x87, 0xC6, 0x41 } } },
    { "documents", ROOT_KNOWN, { 0xFDD39AD0, 0x238F, 0x46AF, { 0xAD, 0xB4, 0x6C, 0x85, 0x48, 0x03, 0x69, 0xC7 } } },
    { "downloads", ROOT_KNOWN, { 0x374DE290, 0x123F, 0x4565, { 0x91, 0x64, 0x39, 0xC4, 0x92, 0x5E, 0x46, 0x7B } } },
    { "music", ROOT_KNOWN, { 0x4BD8D571, 0x6D19, 0x48D3, { 0xBE, 0x97, 0x42, 0x22, 0x20, 0x08, 0x0E, 0x43 } } },
    { "pictures", ROOT_KNOWN, { 0x33E28130, 0x4E1E, 0x4676, { 0x83, 0x5A, 0x98, 0x39, 0x5C, 0x3B, 0xC3, 0xBB } } },
    { "videos", ROOT_KNOWN, { 0x18989B1D, 0x99B5, 0x455B, { 0x84, 0x1C, 0xAB, 0x7C, 0x74, 0xE4, 0xDD, 0xFC } } },
};
constexpr size_t ROOT_COUNT = sizeof(ROOTS) / sizeof(ROOTS[0]);

static bool is_slash(char c) {
    return c == '/' || c == '\\';
}

// What comes before the next slash, and moves `rest` behind it
static Text cut_name(Text *rest) {
    size_t length = 0;
    while (length < rest->length && !is_slash(rest->data[length])) {
        length++;
    }
    Text name = { rest->data, length };
    length += length < rest->length;
    *rest = (Text){ rest->data + length, rest->length - length };
    return name;
}

static bool is_drive(Text path) {
    return path.length >= 2 && ((path.data[0] | 32) >= 'a' && (path.data[0] | 32) <= 'z') && path.data[1] == ':' &&
           (path.length == 2 || is_slash(path.data[2]));
}

static bool is_server(Text path) {
    return path.length > 2 && is_slash(path.data[0]) && is_slash(path.data[1]);
}

// ROOT_COUNT: none
static size_t find_root(Text name) {
    size_t i = 0;
    while (i < ROOT_COUNT && !text_equals(name, ROOTS[i].name)) {
        i++;
    }
    return i;
}

// Stricter than Windows, which changes some names behind the back of programs
static bool check_name(Text name, Error *error) {
    if (name.length == 0) {
        return error_set(error, "invalid", "open", "a path must not have two slashes in a row");
    }
    if (text_equals(name, ".") || text_equals(name, "..")) {
        return error_set(error, "invalid", "open", "a path must not contain . or ..");
    }
    for (size_t i = 0; i < name.length; i++) {
        if ((unsigned char)name.data[i] < 0x20 || strchr("<>:\"|?*", name.data[i]) != nullptr) {
            return error_set(error, "invalid", "open",
                             "a name in a path must not have control characters or any of "
                             "< > : \" | ? *");
        }
    }
    char last = name.data[name.length - 1];
    return (last != '.' && last != ' ') ||
           error_set(error, "invalid", "open", "a name in a path must not end with a dot or a space");
}

bool path_check(Text path, Error *error) {
    if (path.length > PATH_LENGTH_MAX) {
        return error_set(error, "invalid", "open", "a path must have at most %zu bytes", PATH_LENGTH_MAX);
    }
    int  names = 0;
    Text rest  = path;
    if (is_server(path)) {
        rest = (Text){ path.data + 2, path.length - 2 };
    } else if (is_drive(path)) {
        cut_name(&rest);
        names = 2;
    } else if (find_root(cut_name(&rest)) == ROOT_COUNT) {
        return error_set(error, "invalid", "open",
                         "a path must start with a drive such as C:/, or with one of app, data, temp, home, desktop, "
                         "documents, downloads, music, pictures and videos");
    } else {
        names = 2;
    }
    for (; rest.length > 0; names++) {
        if (!check_name(cut_name(&rest), error)) {
            return false;
        }
    }
    return names >= 2 || error_set(error, "invalid", "open", "after a server, a path needs the name of a share");
}

// ---- Folders of Windows

static bool create_data_folder(const wchar_t *path) {
    return CreateDirectoryW(path, nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

static wchar_t *known_folder(Arena *arena, const GUID *id, Error *error) {
    wchar_t *found = nullptr, *copy = nullptr;
    HRESULT  result = SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &found);
    if (FAILED(result)) {
        error_set_os(error, "open", (uint32_t)result);
    } else if ((copy = wide_format(arena, L"%ls", found)) == nullptr) {
        error_set(error, "no_memory", "open", "no memory for a path");
    }
    CoTaskMemFree(found);
    return copy;
}

// Without the last slash. Creates the folder for data
static wchar_t *root_folder(Arena *arena, const PathBase *base, size_t root, Error *error) {
    if (ROOTS[root].kind == ROOT_KNOWN) {
        return known_folder(arena, &ROOTS[root].id, error);
    }
    if (ROOTS[root].kind == ROOT_APP) {
        if (base->app_folder == nullptr) {
            error_set(error, "not_found", "open", "this app has no folder");
            return nullptr;
        }
        return wide_from(arena, text_of(base->app_folder), error);
    }
    if (ROOTS[root].kind == ROOT_TEMP) {
        wchar_t folder[MAX_PATH + 1];
        DWORD   length = GetTempPathW(MAX_PATH + 1, folder);
        if (length == 0 || length > MAX_PATH) {
            error_set_os(error, "open", GetLastError());
            return nullptr;
        }
        folder[length - (length > 3)] = 0;
        return wide_format(arena, L"%ls", folder);
    }
    if (base->data_folder != nullptr) {
        return wide_from(arena, text_of(base->data_folder), error);
    }
    wchar_t *local = known_folder(arena, &ROOTS[root].id, error);
    wchar_t *ours  = local != nullptr ? wide_format(arena, L"%ls\\Lunette", local) : nullptr;
    wchar_t *data  = ours != nullptr ? wide_format(arena, L"%ls\\%hs", ours, base->app_name) : nullptr;
    if (local != nullptr && data == nullptr) {
        error_set(error, "no_memory", "open", "no memory for a path");
    } else if (data != nullptr && (!create_data_folder(ours) || !create_data_folder(data))) {
        error_set_os(error, "open", GetLastError());
        return nullptr;
    }
    return data;
}

static void turn_slashes(wchar_t *path) {
    size_t length = 0;
    for (; path[length] != 0; length++) {
        path[length] = path[length] == L'/' ? L'\\' : path[length];
    }
    if (length > 7 && path[length - 1] == L'\\') { // Longer than "\\?\C:\", which needs it
        path[length - 1] = 0;
    }
}

wchar_t *path_expand(Arena *arena, const PathBase *base, Text path, Error *error) {
    if (!path_check(path, error)) {
        return nullptr;
    }
    Text     rest   = path;
    size_t   root   = find_root(cut_name(&rest));
    wchar_t *folder = nullptr;
    if (!is_drive(path) && !is_server(path)) {
        folder = root_folder(arena, base, root, error);
        if (folder == nullptr) {
            return nullptr;
        }
    } else {
        rest = path;
    }
    wchar_t *names = wide_from(arena, rest, error), *full = nullptr;
    if (names == nullptr) {
        return nullptr;
    }
    if (folder != nullptr) {
        bool is_share = folder[0] == L'\\' && folder[1] == L'\\'; // Folders of a user can lie on a server
        full          = wide_format(arena, is_share ? L"\\\\?\\UNC%ls%ls%ls" : L"\\\\?\\%ls%ls%ls", folder + is_share,
                                    rest.length > 0 ? L"\\" : L"", names);
    } else if (is_server(path)) {
        full = wide_format(arena, L"\\\\?\\UNC\\%ls", names + 2);
    } else {
        full = wide_format(arena, L"\\\\?\\%ls%ls", names, path.length == 2 ? L"\\" : L"");
    }
    if (full == nullptr) {
        error_set(error, "no_memory", "open", "no memory for a path");
        return nullptr;
    }
    turn_slashes(full);
    return full;
}

Text path_plain(Arena *arena, const wchar_t *path) {
    if (_wcsnicmp(path, L"\\\\?\\UNC\\", 8) == 0) {
        const wchar_t *plain = wide_format(arena, L"\\\\%ls", path + 8);
        return plain != nullptr ? wide_to_text(arena, plain, wcslen(plain)) : (Text){};
    }
    path += wcsncmp(path, L"\\\\?\\", 4) == 0 ? 4 : 0;
    return wide_to_text(arena, path, wcslen(path));
}

wchar_t *path_of_file(Arena *arena, void *file, Error *error) {
    DWORD    length = GetFinalPathNameByHandleW(file, nullptr, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    wchar_t *path = length > 0 ? arena_push(arena, ((size_t)length + 1) * sizeof(wchar_t), alignof(wchar_t)) : nullptr;
    if (length == 0) {
        error_set_os(error, "open", GetLastError());
    } else if (path == nullptr) {
        error_set(error, "no_memory", "open", "no memory for a path");
    } else if (GetFinalPathNameByHandleW(file, path, length + 1, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS) > length) {
        error_set(error, "busy", "open", "the file was moved meanwhile");
        path = nullptr;
    }
    return path;
}

bool path_is_inside(const wchar_t *path, const wchar_t *folder) {
    size_t length = wcslen(folder);
    length -= length > 0 && folder[length - 1] == L'\\'; // Of a drive
    return wcslen(path) >= length && (path[length] == 0 || path[length] == L'\\') &&
           CompareStringOrdinal(path, (int)length, folder, (int)length, TRUE) == CSTR_EQUAL;
}
