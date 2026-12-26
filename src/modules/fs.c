#include "modules/fs.h"
#include "base/wide.h"
#include "kernel/remote.h"
#include "modules/modules.h"

#include <windows.h>

#include <stdlib.h>

constexpr size_t FILE_MAX    = 64 << 20; // Of one that is read at once
constexpr size_t ENTRIES_MAX = 100'000;
constexpr DWORD  PIECE       = 4 << 20; // Between two looks at whether somebody still waits
constexpr int    PARENTS_MAX = 64;

static const char READ[] = "fs.read", WRITE[] = "fs.write";

// ---- What the app may reach. The path is checked twice: before anything is opened, so that nobody learns whether a
// file outside exists, and on what was opened, because links can lead anywhere

static bool fail_path(FsJob *job, const char *op, Text path, uint32_t os) {
    Error reason = {};
    error_set_os(&reason, op, os);
    job_fail(&job->job, reason.code, op, "%.*s: %s", (int)path.length, path.data, reason.message);
    job->job.error.os = os;
    return false;
}

static bool refuse(FsJob *job, Text path, const char *capability) {
    return job_fail(&job->job, "denied", "open", "%.*s is in no folder that '%s' in app.toml lists", (int)path.length,
                    path.data, capability);
}

static const Grant *grant_of(const FsJob *job, const char *capability) {
    return capability == READ ? job->read : job->write;
}

// The folders that an app may use: its own ones, then those from app.toml. An empty text after the last one
static Text folder_at(const FsJob *job, const char *capability, size_t index) {
    const Grant *grant = grant_of(job, capability);
    size_t       own   = capability == READ ? 2 : 1;
    if (index < own) {
        return text_of(index == 0 ? "data" : "app");
    }
    return grant != nullptr && index - own < grant->count ? grant->values[index - own] : (Text){};
}

static bool is_same(const wchar_t *a, const wchar_t *b) {
    return CompareStringOrdinal(a, -1, b, -1, TRUE) == CSTR_EQUAL;
}

static bool is_covered(const wchar_t *path, const wchar_t *chosen, bool is_folder) {
    return is_folder ? path_is_inside(path, chosen) : is_same(path, chosen);
}

static bool is_all(const FsJob *job, const char *capability) {
    return grant_of(job, capability) != nullptr && grant_of(job, capability)->is_all;
}

// Whether the text of the path lies in one of them
static bool may_open(FsJob *job, Text path, const wchar_t *full, const char *capability) {
    if (is_all(job, capability)) {
        return true;
    }
    for (size_t i = 0; folder_at(job, capability, i).length > 0; i++) {
        Error          ignored = {};
        const wchar_t *folder  = path_expand(&job->job.arena, &job->base, folder_at(job, capability, i), &ignored);
        if (folder != nullptr && path_is_inside(full, folder)) {
            return true;
        }
    }
    for (const Choice *choice = job->choices; choice != nullptr; choice = choice->next) {
        if (is_covered(full, choice->full, choice->is_folder)) {
            return true;
        }
    }
    return refuse(job, path, capability);
}

// Whether an open file does. `real` becomes its path without links
static bool may_use(FsJob *job, Text path, HANDLE file, const char *capability, wchar_t **real) {
    *real = path_of_file(&job->job.arena, file, &job->job.error);
    if (*real == nullptr || is_all(job, capability)) {
        return *real != nullptr;
    }
    bool found = false;
    for (size_t i = 0; folder_at(job, capability, i).length > 0 && !found; i++) {
        Error          ignored = {};
        const wchar_t *folder  = path_expand(&job->job.arena, &job->base, folder_at(job, capability, i), &ignored);
        HANDLE open = folder != nullptr ? CreateFileW(folder, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                                      nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr)
                                        : INVALID_HANDLE_VALUE;
        if (open != INVALID_HANDLE_VALUE) {
            const wchar_t *real_folder = path_of_file(&job->job.arena, open, &ignored);
            found                      = real_folder != nullptr && path_is_inside(*real, real_folder);
            CloseHandle(open);
        }
    }
    for (const Choice *choice = job->choices; choice != nullptr && !found; choice = choice->next) {
        found = is_covered(*real, choice->real, choice->is_folder);
    }
    return found || refuse(job, path, capability);
}

static const wchar_t *expand(FsJob *job, Text path) {
    return path_expand(&job->job.arena, &job->base, path, &job->job.error);
}

// An existing file or folder. INVALID_HANDLE_VALUE, with the error of the job, if it may not be used
static HANDLE open_existing(FsJob *job, Text path, DWORD access, const char *capability, wchar_t **real) {
    const wchar_t *full = expand(job, path);
    if (full == nullptr || !may_open(job, path, full, capability)) {
        return INVALID_HANDLE_VALUE;
    }
    // A share of a server can also hold pipes: whoever is at the other end must not act as us
    HANDLE file = CreateFileW(full, access | FILE_READ_ATTRIBUTES,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                              FILE_FLAG_BACKUP_SEMANTICS | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        fail_path(job, "open", path, GetLastError());
        return file;
    }
    if ((GetFileType(file) != FILE_TYPE_DISK &&
         !job_fail(&job->job, "invalid", "open", "%.*s is no file on a disk", (int)path.length, path.data)) ||
        !may_use(job, path, file, capability, real)) {
        CloseHandle(file);
        return INVALID_HANDLE_VALUE;
    }
    return file;
}

// A place for a file: its folder, which stays open so that nobody can put another one there, and its real path
typedef struct {
    HANDLE   folder;
    wchar_t *path;
} Place;

static void leave(Place *place) {
    CloseHandle(place->folder);
}

// Whether it is one of the folders that the app may write to, and not something in it
static bool is_own_root(FsJob *job, const wchar_t *full) {
    for (size_t i = 0; folder_at(job, WRITE, i).length > 0 && !is_all(job, WRITE); i++) {
        Error          ignored = {};
        const wchar_t *folder  = path_expand(&job->job.arena, &job->base, folder_at(job, WRITE, i), &ignored);
        if (folder != nullptr && path_is_inside(folder, full)) {
            return true;
        }
    }
    for (const Choice *choice = job->choices; choice != nullptr; choice = choice->next) {
        if (choice->is_folder && is_same(full, choice->full)) {
            return true;
        }
    }
    return false;
}

// The place of a file that was chosen, where nothing else in its folder may be used. nullptr: it is none
static const wchar_t *chosen_place(const FsJob *job, const wchar_t *full) {
    for (const Choice *choice = job->choices; choice != nullptr; choice = choice->next) {
        if (!choice->is_folder && is_same(full, choice->full)) {
            return choice->place;
        }
    }
    return nullptr;
}

static wchar_t *join(Arena *arena, const wchar_t *folder, const wchar_t *name) {
    bool has_slash = folder[wcslen(folder) - 1] == L'\\';
    return wide_format(arena, has_slash ? L"%ls%ls" : L"%ls\\%ls", folder, name);
}

static bool enter(FsJob *job, Text path, Place *place) {
    const wchar_t *full = expand(job, path);
    if (full == nullptr || !may_open(job, path, full, WRITE)) {
        return false;
    }
    if (is_own_root(job, full)) {
        return job_fail(&job->job, "denied", "open",
                        "%.*s itself is a folder that '%s' covers, which the app cannot create or replace",
                        (int)path.length, path.data, WRITE);
    }
    wchar_t *folder = wide_format(&job->job.arena, L"%ls", full), *real;
    wchar_t *slash  = folder != nullptr ? wcsrchr(folder, L'\\') : nullptr;
    if (slash == nullptr) {
        return job_fail(&job->job, "no_memory", "open", "no memory for a path");
    }
    if (slash[1] == 0) {
        return job_fail(&job->job, "invalid", "open", "%.*s is a whole drive", (int)path.length, path.data);
    }
    const wchar_t *name                             = full + (slash - folder) + 1;
    slash[folder[5] == L':' && slash == folder + 6] = 0; // Only a drive keeps its slash
    // Without FILE_SHARE_DELETE: neither it nor a folder above it can be renamed or replaced now
    HANDLE open = CreateFileW(folder, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                              FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (open == INVALID_HANDLE_VALUE) {
        return fail_path(job, "open", path, GetLastError());
    }
    const wchar_t *chosen = chosen_place(job, full);
    if (chosen != nullptr && (real = path_of_file(&job->job.arena, open, &job->job.error)) != nullptr) {
        *place = (Place){ open, join(&job->job.arena, real, name) };
        if (place->path != nullptr && is_same(place->path, chosen)) {
            return true;
        }
        chosen = nullptr; // A link has come into its way. Perhaps another capability covers that
    }
    if (chosen == nullptr && may_use(job, path, open, WRITE, &real)) {
        *place = (Place){ open, join(&job->job.arena, real, name) };
        if (place->path != nullptr) {
            return true;
        }
        job_fail(&job->job, "no_memory", "open", "no memory for a path");
    }
    CloseHandle(open);
    return false;
}

// ---- Work

bool fs_job_read(FsJob *job, size_t most) {
    Job     *base = &job->job;
    wchar_t *real;
    if (base->app->outside != nullptr) {
        return remote_fetch(base, &FS_MODULE.functions[0], job->path, &job->length) &&
               (job->length <= most ||
                job_fail(base, "too_large", "read", "%s is larger than %zu MB", job->path.data, most >> 20));
    }
    HANDLE file = open_existing(job, job->path, GENERIC_READ, READ, &real);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    FILE_STANDARD_INFO info = {};
    bool               ok   = GetFileInformationByHandleEx(file, FileStandardInfo, &info, sizeof(info)) ||
                              fail_path(job, "read", job->path, GetLastError());
    if (ok && info.Directory) {
        ok = job_fail(base, "invalid", "read", "%s is a folder", job->path.data);
    } else if (ok && (uint64_t)info.EndOfFile.QuadPart > most) {
        ok = job_fail(base, "too_large", "read", "%s is larger than %zu MB", job->path.data, most >> 20);
    }
    size_t size = (size_t)info.EndOfFile.QuadPart, done = 0;
    DWORD  count = 1;
    ok           = ok && job_grow(base, size);
    while (ok && done < size && count > 0 && !job_is_stopped(base)) { // Shorter if somebody cuts it meanwhile
        DWORD piece = size - done < PIECE ? (DWORD)(size - done) : PIECE;
        ok          = ReadFile(file, base->block + done, piece, &count, nullptr) ||
                      fail_path(job, "read", job->path, GetLastError());
        done += count;
    }
    CloseHandle(file);
    job->length = done;
    return ok;
}

static void read_work(Job *base) {
    FsJob *job   = (FsJob *)base;
    base->result = fs_job_read(job, FILE_MAX) ? job_take_block(base, job->length) : (Value){};
}

static bool write_all(FsJob *job, HANDLE file) {
    bool ok = true;
    for (size_t done = 0; ok && done < job->length;) {
        DWORD piece = job->length - done < PIECE ? (DWORD)(job->length - done) : PIECE, count = 0;
        ok = !job_is_stopped(&job->job) || job_fail(&job->job, "cancelled", "write", "nobody waits for it");
        ok = ok && (WriteFile(file, job->job.block + done, piece, &count, nullptr) ||
                    fail_path(job, "write", job->path, GetLastError()));
        done += count;
    }
    return ok;
}

static bool is_link(const wchar_t *path) {
    WIN32_FIND_DATAW data;
    HANDLE           find = FindFirstFileW(path, &data);
    if (find == INVALID_HANDLE_VALUE) {
        return false;
    }
    FindClose(find);
    return (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && IsReparseTagNameSurrogate(data.dwReserved0);
}

// Into a new file first, which then takes the place of the old one. So nobody ever sees half of it
static void write_work(Job *base) {
    static LONG number;
    FsJob      *job = (FsJob *)base;
    Place       place;
    if (!enter(job, job->path, &place)) {
        return;
    }
    wchar_t *next =
        wide_format(&base->arena, L"%ls.%lx-%lx.tmp", place.path, GetCurrentProcessId(), InterlockedIncrement(&number));
    bool ok = next != nullptr || job_fail(base, "no_memory", "write", "no memory for a path");
    if (ok && is_link(place.path)) {
        ok = job_fail(base, "invalid", "write", "%s is a link", job->path.data);
    }
    HANDLE file = ok ? CreateFileW(next, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)
                     : INVALID_HANDLE_VALUE;
    if (file != INVALID_HANDLE_VALUE) {
        ok = write_all(job, file);
        ok = ok && (FlushFileBuffers(file) || fail_path(job, "write", job->path, GetLastError()));
        CloseHandle(file);
        ok = ok && (MoveFileExW(next, place.path, MOVEFILE_REPLACE_EXISTING) ||
                    fail_path(job, "write", job->path, GetLastError()));
        if (!ok) {
            DeleteFileW(next);
        }
    } else if (ok) {
        fail_path(job, "write", job->path, GetLastError());
    }
    leave(&place);
}

static void append_work(Job *base) {
    FsJob *job = (FsJob *)base;
    Place  place;
    if (!enter(job, job->path, &place)) {
        return;
    }
    HANDLE file = is_link(place.path) ? INVALID_HANDLE_VALUE
                                      : CreateFileW(place.path, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        wchar_t *real;
        if (may_use(job, job->path, file, WRITE, &real)) { // Somebody may have put a link there since is_link
            write_all(job, file);
        }
        CloseHandle(file);
    } else if (is_link(place.path)) {
        job_fail(base, "invalid", "write", "%s is a link", job->path.data);
    } else {
        fail_path(job, "write", job->path, GetLastError());
    }
    leave(&place);
}

static void remove_work(Job *base) {
    FsJob *job = (FsJob *)base;
    Place  place;
    if (!enter(job, job->path, &place)) {
        return;
    }
    DWORD attributes = GetFileAttributesW(place.path);
    bool  is_folder  = attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (!(is_folder ? RemoveDirectoryW(place.path) : DeleteFileW(place.path))) { // Of a link, only the link
        fail_path(job, "remove", job->path, GetLastError());
    }
    leave(&place);
}

static void move_work(Job *base) {
    FsJob *job = (FsJob *)base;
    Place  from, to;
    if (!enter(job, job->path, &from)) {
        return;
    }
    if (enter(job, job->to, &to)) {
        if (!MoveFileExW(from.path, to.path, MOVEFILE_COPY_ALLOWED)) {
            DWORD os = GetLastError();
            fail_path(job, "move", os == ERROR_ALREADY_EXISTS || os == ERROR_FILE_EXISTS ? job->to : job->path, os);
        }
        leave(&to);
    }
    leave(&from);
}

static DWORD CALLBACK copy_progress(LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER, DWORD, DWORD, HANDLE,
                                    HANDLE, void *job) {
    return job_is_stopped(job) ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
}

static void copy_work(Job *base) {
    FsJob   *job = (FsJob *)base;
    Place    to;
    wchar_t *real;
    HANDLE   from = open_existing(job, job->path, 0, READ, &real);
    if (from == INVALID_HANDLE_VALUE) {
        return;
    }
    if (enter(job, job->to, &to)) {
        if (!CopyFileExW(real, to.path, copy_progress, job, nullptr, COPY_FILE_FAIL_IF_EXISTS)) {
            DWORD os = GetLastError();
            fail_path(job, "copy", os == ERROR_FILE_EXISTS || os == ERROR_ALREADY_EXISTS ? job->to : job->path, os);
        }
        leave(&to);
    }
    CloseHandle(from);
}

// With all folders on the way to it. Cuts the path at its end until there is one that exists
static void create_folder_work(Job *base) {
    FsJob *job  = (FsJob *)base;
    Text   path = job->path;
    size_t ends[PARENTS_MAX];
    int    count = 0;
    Place  place;
    while (path.length > 0 && (path.data[path.length - 1] == '/' || path.data[path.length - 1] == '\\')) {
        path.length--;
    }
    wchar_t *real;
    HANDLE   there = open_existing(job, path, 0, WRITE, &real); // Also one of the folders that app.toml lists
    if (there != INVALID_HANDLE_VALUE) {
        FILE_STANDARD_INFO info = {};
        GetFileInformationByHandleEx(there, FileStandardInfo, &info, sizeof(info));
        CloseHandle(there);
        if (!info.Directory) {
            job_fail(base, "exists", "create", "%.*s is a file", (int)path.length, path.data);
        }
        return;
    }
    if (strcmp(base->error.code, "not_found") != 0) {
        return;
    }
    base->error = (Error){};
    while (!enter(job, path, &place)) {
        size_t length = path.length;
        while (length > 0 && path.data[length - 1] != '/' && path.data[length - 1] != '\\') {
            length--;
        }
        if (strcmp(base->error.code, "not_found") != 0 || length < 2 || count == PARENTS_MAX) {
            return;
        }
        ends[count++] = path.length;
        path.length   = length - 1;
        base->error   = (Error){};
    }
    for (bool ok = true; ok; count--) {
        bool is_last     = count == 0;
        ok               = CreateDirectoryW(place.path, nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
        DWORD attributes = ok ? GetFileAttributesW(place.path) : 0;
        if (!ok) {
            fail_path(job, "create", path, GetLastError());
        } else if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            ok = job_fail(base, "exists", "create", "%.*s is a file", (int)path.length, path.data);
        }
        leave(&place);
        if (!ok || is_last) {
            return;
        }
        path.length = ends[count - 1];
        ok          = enter(job, path, &place);
    }
}

// ---- What is there

static double to_unix(LARGE_INTEGER ticks) {
    constexpr int64_t FROM_1601_TO_1970 = 116'444'736'000'000'000;
    return (double)(ticks.QuadPart - FROM_1601_TO_1970) / 1e7;
}

static const char INFO_FIELDS[] = "name: string, size: integer, modified: number, is_folder: boolean, is_link: boolean";
constexpr int     INFO_COUNT    = 5;

static Value info_value(Value *fields, Text name, int64_t size, LARGE_INTEGER modified, DWORD attributes, DWORD tag) {
    bool is_folder = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    fields[0]      = value_text(name);
    fields[1]      = value_integer(is_folder ? 0 : size);
    fields[2]      = value_number(to_unix(modified));
    fields[3]      = value_boolean(is_folder);
    fields[4]      = value_boolean((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && IsReparseTagNameSurrogate(tag));
    return value_list(VALUE_RECORD, fields, INFO_COUNT);
}

// Of what a link leads to, because that is what `read` would read
static void info_work(Job *base) {
    FsJob   *job = (FsJob *)base;
    wchar_t *real;
    HANDLE   file = open_existing(job, job->path, 0, READ, &real);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    FILE_BASIC_INFO    times  = {};
    FILE_STANDARD_INFO sizes  = {};
    Value             *fields = job_values(base, INFO_COUNT);
    const wchar_t     *name   = wcsrchr(real, L'\\') + 1;
    Text               text   = job_text(base, name, wcslen(name));
    if (!GetFileInformationByHandleEx(file, FileBasicInfo, &times, sizeof(times)) ||
        !GetFileInformationByHandleEx(file, FileStandardInfo, &sizes, sizeof(sizes))) {
        fail_path(job, "read", job->path, GetLastError());
    } else if (fields != nullptr) {
        base->result = info_value(fields, text, sizes.EndOfFile.QuadPart, times.LastWriteTime, times.FileAttributes, 0);
    }
    CloseHandle(file);
}

static int compare_names(const void *a, const void *b) {
    const Value *x = ((const Value *)a)->list.items, *y = ((const Value *)b)->list.items;
    return strcmp(x->text.data, y->text.data);
}

typedef struct Found {
    struct Found *next;
    Value         fields[INFO_COUNT];
} Found;

static void list_work(Job *base) {
    FsJob   *job = (FsJob *)base;
    wchar_t *real;
    HANDLE   folder = open_existing(job, job->path, 0, READ, &real);
    if (folder == INVALID_HANDLE_VALUE) {
        return;
    }
    WIN32_FIND_DATAW data;
    Found           *first = nullptr;
    size_t           count = 0;
    bool             slash = real[wcslen(real) - 1] == L'\\';
    const wchar_t   *all   = wide_format(&base->arena, slash ? L"%ls*" : L"%ls\\*", real);
    HANDLE           find  = INVALID_HANDLE_VALUE;
    DWORD            os    = ERROR_NOT_ENOUGH_MEMORY;
    if (all != nullptr) {
        find = FindFirstFileExW(all, FindExInfoBasic, &data, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        os   = GetLastError();
    }
    if (find == INVALID_HANDLE_VALUE) {
        fail_path(job, "list", job->path, os == ERROR_DIRECTORY ? ERROR_PATH_NOT_FOUND : os);
        CloseHandle(folder);
        return;
    }
    do {
        if (wcscmp(data.cFileName, L".") == 0 || wcscmp(data.cFileName, L"..") == 0) {
            continue;
        }
        Found *found = job_push(base, sizeof(*found), alignof(Found));
        if (++count > ENTRIES_MAX) {
            job_fail(base, "too_large", "list", "%s has more than %zu entries", job->path.data, ENTRIES_MAX);
        }
        if (base->error.code == nullptr) {
            LARGE_INTEGER size     = { .LowPart = data.nFileSizeLow, .HighPart = (LONG)data.nFileSizeHigh };
            LARGE_INTEGER modified = { .LowPart  = data.ftLastWriteTime.dwLowDateTime,
                                       .HighPart = (LONG)data.ftLastWriteTime.dwHighDateTime };
            info_value(found->fields, job_text(base, data.cFileName, wcslen(data.cFileName)), size.QuadPart, modified,
                       data.dwFileAttributes, data.dwReserved0);
            found->next = first;
            first       = found;
        }
    } while (base->error.code == nullptr && !job_is_stopped(base) && FindNextFileW(find, &data));
    FindClose(find);
    CloseHandle(folder);
    Value *items = job_values(base, count);
    if (base->error.code == nullptr) {
        size_t i = 0;
        for (; first != nullptr; first = first->next) {
            items[i++] = value_list(VALUE_RECORD, first->fields, INFO_COUNT);
        }
        qsort(items, i, sizeof(Value), compare_names);
        base->result = value_list(VALUE_LIST, items, i);
    }
}

// ---- What the user chooses

typedef struct {
    Choice *first;
} Choices;

static void forget_choices(void *) {} // They lie in memory of the app

static const StateType CHOICES = { .size = sizeof(Choices), .destroy = forget_choices };

Choice *fs_choose(Job *job, Text path, bool is_folder) {
    PathBase       none   = {};
    Choice        *choice = job_push(job, sizeof(*choice), alignof(Choice));
    const wchar_t *full   = path_expand(&job->arena, &none, path, &job->error);
    wchar_t       *folder = full != nullptr ? wide_format(&job->arena, L"%ls", full) : nullptr;
    wchar_t       *slash  = folder != nullptr ? wcsrchr(folder, L'\\') : nullptr;
    if (choice == nullptr || slash == nullptr) {
        job_fail(job, "no_memory", "choose", "no memory for a path");
        return nullptr;
    }
    slash[1]    = 0;
    DWORD  all  = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    HANDLE open = CreateFileW(folder, 0, all, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (open == INVALID_HANDLE_VALUE) {
        job_fail_os(job, "choose", GetLastError());
        return nullptr;
    }
    const wchar_t *real = path_of_file(&job->arena, open, &job->error);
    CloseHandle(open);
    *choice       = (Choice){ .full = full, .is_folder = is_folder };
    choice->place = choice->real = real != nullptr ? join(&job->arena, real, full + (slash - folder) + 1) : nullptr;
    // If there is something already, it may be a link
    open = CreateFileW(full, 0, all, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (open != INVALID_HANDLE_VALUE) {
        choice->real = path_of_file(&job->arena, open, &job->error);
        CloseHandle(open);
    }
    if (choice->place == nullptr || choice->real == nullptr) {
        job_fail(job, "no_memory", "choose", "no memory for a path");
        return nullptr;
    }
    return choice;
}

bool fs_keep_choice(App *app, const Choice *choice) {
    if (choice == nullptr) {
        return true;
    }
    Choices *choices = app_state(app, &CHOICES);
    if (choices == nullptr) {
        return false;
    }
    for (const Choice *old = choices->first; old != nullptr; old = old->next) {
        if (old->is_folder == choice->is_folder && is_same(old->full, choice->full) &&
            is_same(old->place, choice->place) && is_same(old->real, choice->real)) {
            return true; // Whoever saves a file a hundred times has chosen one
        }
    }
    Choice *kept = arena_push(&app->kept, sizeof(*kept), alignof(Choice));
    if (kept == nullptr) {
        return false;
    }
    *kept = (Choice){ .next      = choices->first,
                      .full      = wide_format(&app->kept, L"%ls", choice->full),
                      .place     = wide_format(&app->kept, L"%ls", choice->place),
                      .real      = wide_format(&app->kept, L"%ls", choice->real),
                      .is_folder = choice->is_folder };
    if (kept->full == nullptr || kept->place == nullptr || kept->real == nullptr) {
        return false;
    }
    choices->first = kept;
    return true;
}

// ---- Functions

void *fs_job_create(Call *call, size_t size, Text path, void (*work)(Job *)) {
    FsJob *job = job_create(call, size, work);
    if (job != nullptr) {
        job->base              = package_base(call->app->package);
        job->read              = app_grant(call->app, READ);
        job->write             = app_grant(call->app, WRITE);
        const Choices *choices = app_state(call->app, &CHOICES);
        job->choices           = choices != nullptr ? choices->first : nullptr;
        job->path              = job_copy(&job->job, path);
    }
    return job;
}

static FsJob *create(Call *call, void (*work)(Job *)) {
    return fs_job_create(call, sizeof(FsJob), call->arguments[0].text, work);
}

static CallStatus start(Call *call, FsJob *job) {
    return job_start(call, job != nullptr ? &job->job : nullptr);
}

static CallStatus start_with_text(Call *call, void (*work)(Job *)) {
    FsJob *job  = create(call, work);
    Text   text = call->arguments[1].text;
    if (job != nullptr && job_grow(&job->job, text.length)) {
        memcpy(job->job.block, text.data, text.length);
        job->length = text.length;
    }
    return start(call, job);
}

static CallStatus start_with_two(Call *call, void (*work)(Job *)) {
    FsJob *job = create(call, work);
    if (job != nullptr) {
        job->to = job_copy(&job->job, call->arguments[1].text);
    }
    return start(call, job);
}

static CallStatus fs_read(Call *call) {
    return start(call, create(call, read_work));
}

static CallStatus fs_write(Call *call) {
    return start_with_text(call, write_work);
}

static CallStatus fs_append(Call *call) {
    return start_with_text(call, append_work);
}

static void drives_work(Job *base) {
    constexpr int FIELDS = 5, LETTERS = 26;
    DWORD         drives = GetLogicalDrives();
    size_t        count  = 0;
    Value        *items  = job_values(base, LETTERS);
    for (int i = 0; i < LETTERS && !job_is_stopped(base); i++) {
        ULARGE_INTEGER free = {}, size = {};
        wchar_t        root[] = { (wchar_t)(L'A' + i), L':', L'\\', 0 }, name[MAX_PATH + 1] = L"";
        UINT           type = (drives >> i & 1) != 0 ? GetDriveTypeW(root) : DRIVE_NO_ROOT_DIR;
        if (type == DRIVE_NO_ROOT_DIR || !GetDiskFreeSpaceExW(root, &free, &size, nullptr)) {
            continue; // Also without a disk in it
        }
        GetVolumeInformationW(root, name, MAX_PATH + 1, nullptr, nullptr, nullptr, nullptr, 0);
        char   path[] = { (char)('A' + i), ':', '/', 0 };
        Value *fields = job_values(base, FIELDS);
        if (items == nullptr || fields == nullptr) {
            return;
        }
        fields[0]      = value_text(job_copy(base, text_of(path)));
        fields[1]      = value_text(job_text(base, name, wcslen(name)));
        fields[2]      = value_integer((int64_t)size.QuadPart);
        fields[3]      = value_integer((int64_t)free.QuadPart);
        fields[4]      = value_boolean(type == DRIVE_FIXED);
        items[count++] = value_list(VALUE_RECORD, fields, FIELDS);
    }
    base->result = value_list(VALUE_LIST, items, count);
}

static CallStatus fs_drives(Call *call) {
    return job_start(call, job_create(call, sizeof(Job), drives_work));
}

static CallStatus fs_list(Call *call) {
    return start(call, create(call, list_work));
}

static CallStatus fs_info(Call *call) {
    return start(call, create(call, info_work));
}

static CallStatus fs_create_folder(Call *call) {
    return start(call, create(call, create_folder_work));
}

static CallStatus fs_remove(Call *call) {
    return start(call, create(call, remove_work));
}

static CallStatus fs_move(Call *call) {
    return start_with_two(call, move_work);
}

static CallStatus fs_copy(Call *call) {
    return start_with_two(call, copy_work);
}

static CallStatus fs_path(Call *call) {
    PathBase       base = package_base(call->app->package);
    const wchar_t *full = path_expand(&call->app->call, &base, call->arguments[0].text, &call->error);
    Text           text = full != nullptr ? path_plain(&call->app->call, full) : (Text){};
    if (full != nullptr && text.data == nullptr) {
        return call_fail(call, "no_memory", "open", "no memory for a path");
    }
    call->result = value_text(text);
    return full != nullptr ? CALL_OK : CALL_FAILED;
}

static const Function FUNCTIONS[] = {
    { "read", fs_read, "path: string", "later string | error", nullptr,
      "Reads a whole file, up to 64 MB. `fs.read` in app.toml has to list its folder." },
    { "write", fs_write, "path: string, text: string", "later error", nullptr,
      "Writes a whole file. It takes the place of an old one at once, so nobody ever sees half of it. `fs.write` in "
      "app.toml has to list its folder." },
    { "append", fs_append, "path: string, text: string", "later error", nullptr,
      "Writes at the end of a file, and creates it if there is none. Needs `fs.write`." },
    { "list", fs_list, "folder: string", "later FileInfo[] | error", nullptr,
      "Says what is in a folder, sorted by name. Needs `fs.read`." },
    { "info", fs_info, "path: string", "later FileInfo | error", nullptr,
      "Tells about a file or folder. Without one, the error has the code `not_found`. Needs `fs.read`." },
    { "create_folder", fs_create_folder, "path: string", "later error", nullptr,
      "Creates a folder and those above it. It is no error if there is one already. Needs `fs.write`." },
    { "remove", fs_remove, "path: string", "later error", nullptr,
      "Deletes a file, a link or an empty folder for good, not into the recycle bin. Needs `fs.write`." },
    { "move", fs_move, "from: string, to: string", "later error", nullptr,
      "Moves or renames a file or folder. It is an error if there is something already. Needs `fs.write` for both." },
    { "copy", fs_copy, "from: string, to: string", "later error", nullptr,
      "Copies a file. It is an error if there is something already. Needs `fs.read` and `fs.write`." },
    { "drives", fs_drives, "", "later Drive[] | error", "fs.drives",
      "Says which drives there are and how full they are. Not those without a disk in them." },
    { "path", fs_path, "path: string", "string | error", nullptr,
      "Gives the full path of Windows for `documents/notes.txt`, for other programs." },
};
static const RecordType RECORDS[] = {
    { "FileInfo", INFO_FIELDS, "A file or folder. `modified` is in seconds since 1970, as `time.unix`." },
    { "Drive", "path: string, name: string, size: integer, free: integer, is_fixed: boolean",
      "`path` is such as `C:/`. `free` is what this user can still fill, in bytes. `is_fixed` is true for those that "
      "are "
      "built in." },
    {},
};
static const Scope SCOPES[] = {
    { READ, path_check, "folders whose files the app may read" },
    { WRITE, path_check, "folders whose files the app may write, move and delete" },
    {},
};

const Module FS_MODULE = {
    .name = "fs",
    .help = "Files and folders. A path starts with a drive such as `C:/`, a server, or one of these names: `data` for "
            "files of the app itself, `app` for the folder of the app, `temp`, `home`, `desktop`, `documents`, "
            "`downloads`, `music`, `pictures`, `videos`. An app may always use `data`, and read `app`. What the user "
            "picks in a dialog of `ui` may be read and "
            "written as well, until the app ends.",
    .records        = RECORDS,
    .scopes         = SCOPES,
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
