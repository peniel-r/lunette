// Dialogs of Windows. Each has a thread of its own, on which Windows runs its loop, so that tasks go on
#include "modules/dialog.h"
#include "base/wide.h"
#include "kernel/remote.h"
#include "modules/fs.h"
#include "modules/modules.h"
#include "platform/path.h"

#include <windows.h>

#include <commctrl.h>
#include <shobjidl.h>

constexpr UINT CHECK_MS    = 100; // How often a dialog looks whether anyone still waits for it
constexpr int  BUTTONS_MAX = 8, TYPES_MAX = 32;
constexpr int  FIRST_BUTTON = 100; // Below are those of Windows, such as IDCANCEL
constexpr WORD ICON_LUNETTE = 1;   // Matches src/lunette.rc

const char DIALOG_QUESTION[]  = "text: string, details?: string, title?: string, buttons?: string[], icon?: string";
const char DIALOG_FILE_TYPE[] = "name: string, patterns: string[]";
const char DIALOG_FILE[]      = "title?: string, folder?: string, name?: string, types?: FileType[], several?: boolean";

// ---- Questions

typedef struct {
    Job               job;
    HWND              owner;
    TASKDIALOGCONFIG  config;
    TASKDIALOG_BUTTON buttons[BUTTONS_MAX];
} Question;

static void show_dialog_icon(HWND window) {
    HINSTANCE instance = GetModuleHandleW(nullptr);
    UINT      dpi      = GetDpiForWindow(window);
    HICON     big =
        (HICON)LoadImageW(instance, MAKEINTRESOURCEW(ICON_LUNETTE), IMAGE_ICON, GetSystemMetricsForDpi(SM_CXICON, dpi),
                          GetSystemMetricsForDpi(SM_CYICON, dpi), LR_SHARED);
    HICON small = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(ICON_LUNETTE), IMAGE_ICON,
                                    GetSystemMetricsForDpi(SM_CXSMICON, dpi), GetSystemMetricsForDpi(SM_CYSMICON, dpi),
                                    LR_SHARED);
    if (big != nullptr) {
        SendMessageW(window, WM_SETICON, ICON_BIG, (LPARAM)big);
    }
    if (small != nullptr) {
        SendMessageW(window, WM_SETICON, ICON_SMALL, (LPARAM)small);
    }
}

static HRESULT CALLBACK watch(HWND window, UINT message, WPARAM, LPARAM, LONG_PTR user) {
    if (message == TDN_CREATED) {
        show_dialog_icon(window);
    }
    if (message == TDN_TIMER && job_is_stopped((const Job *)user)) {
        SendMessageW(window, TDM_CLICK_BUTTON, IDCANCEL, 0);
    }
    return S_OK;
}

static void ask_work(Job *base) {
    typedef HRESULT(WINAPI * Show)(const TASKDIALOGCONFIG *, int *, int *, BOOL *);
    Question *job     = (Question *)base;
    HMODULE   library = LoadLibraryW(L"comctl32.dll"); // Version 6, which our manifest asks for
    Show      show = library != nullptr ? (Show)(void (*)(void))GetProcAddress(library, "TaskDialogIndirect") : nullptr;
    int       button = 0;
    if (show == nullptr) {
        job_fail(base, "unavailable", "ask", "Windows has no dialogs for this program");
        return;
    }
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HRESULT result = show(&job->config, &button, nullptr, nullptr);
    if (FAILED(result)) {
        job_fail_os(base, "ask", (uint32_t)result);
    } else if (button >= FIRST_BUTTON) {
        base->result = value_integer(button - FIRST_BUTTON + 1);
    } // Otherwise it was closed, and the result stays nil
}

CallStatus dialog_ask(Call *call, HWND owner) {
    enum { TEXT, DETAILS, TITLE, BUTTONS, ICON };
    const Value *fields = call->arguments[0].list.items;
    Text         icon   = fields[ICON].kind == VALUE_TEXT ? fields[ICON].text : text_of("none");
    size_t       count  = fields[BUTTONS].kind == VALUE_LIST ? fields[BUTTONS].list.count : 0;
    PCWSTR       symbol = text_equals(icon, "info")      ? TD_INFORMATION_ICON
                          : text_equals(icon, "warning") ? TD_WARNING_ICON
                          : text_equals(icon, "error")   ? TD_ERROR_ICON
                                                         : nullptr;
    if (count > (size_t)BUTTONS_MAX) {
        return call_misuse(call, "a question can have at most %d buttons", BUTTONS_MAX);
    }
    if (symbol == nullptr && !text_equals(icon, "none")) {
        return call_misuse(call, "icon must be 'none', 'info', 'warning' or 'error'");
    }
    Question *job = job_create(call, sizeof(*job), ask_work);
    if (job == nullptr) {
        return job_start(call, nullptr);
    }
    for (size_t i = 0; i < count; i++) {
        job->buttons[i] =
            (TASKDIALOG_BUTTON){ FIRST_BUTTON + (int)i, job_wide(&job->job, fields[BUTTONS].list.items[i].text) };
    }
    if (count == 0) {
        job->buttons[count++] = (TASKDIALOG_BUTTON){ FIRST_BUTTON, L"OK" };
    }
    Text title = fields[TITLE].kind == VALUE_TEXT ? fields[TITLE].text : text_of(call->app->package->name);
    job->config =
        (TASKDIALOGCONFIG){ .cbSize             = sizeof(TASKDIALOGCONFIG),
                            .hwndParent         = owner,
                            .dwFlags            = TDF_ALLOW_DIALOG_CANCELLATION | TDF_CALLBACK_TIMER |
                                                  TDF_POSITION_RELATIVE_TO_WINDOW | TDF_SIZE_TO_CONTENT,
                            .pszWindowTitle     = job_wide(&job->job, title),
                            .pszMainIcon        = symbol,
                            .pszMainInstruction = job_wide(&job->job, fields[TEXT].text),
                            .pszContent = fields[DETAILS].kind == VALUE_TEXT ? job_wide(&job->job, fields[DETAILS].text)
                                                                             : nullptr,
                            .cButtons   = (UINT)count,
                            .pButtons   = job->buttons,
                            .pfCallback = watch,
                            .lpCallbackData = (LONG_PTR)job };
    return job_start(call, &job->job);
}

// ---- Files

typedef enum { FILES_OPEN, FILES_SAVE, FILES_FOLDER } FilesKind;

typedef struct {
    Job               job;
    FilesKind         kind;
    HWND              owner;
    wchar_t          *title, *folder, *name;
    COMDLG_FILTERSPEC types[TYPES_MAX];
    UINT              type_count;
    bool              is_several;
    Choice           *chosen;
} Files;

// The dialog that runs on this thread, for the timer
static thread_local struct {
    Files       *job;
    IFileDialog *dialog;
} t_shown;

static BOOL CALLBACK cancel_dialog(HWND window, LPARAM main) {
    wchar_t name[8] = {};
    GetClassNameW(window, name, 8);
    if (wcscmp(name, L"#32770") == 0 && IsWindowEnabled(window) &&
        (GetWindowLongW(window, GWL_STYLE) & WS_VISIBLE) != 0) {
        if (window != (HWND)main) {
            PostMessageW(window, TDM_CLICK_BUTTON, IDNO, 0);
            PostMessageW(window, WM_COMMAND, IDNO, 0);
        }
        PostMessageW(window, WM_COMMAND, IDCANCEL, 0);
    }
    return TRUE;
}

// IFileDialog has Close, but it does nothing any more once it was called while Windows still loaded the dialog. So this
// does what Escape does, as soon as there is something to see. A question on top, such as whether to replace a file,
// comes first, and the dialog below is disabled until then. No and Cancel both leave everything as it is
static void CALLBACK check_files(HWND, UINT, UINT_PTR, DWORD) {
    static const GUID WINDOW = { 0x00000114, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
    IOleWindow       *source = nullptr;
    HWND              window = nullptr;
    if (job_is_stopped(&t_shown.job->job) &&
        SUCCEEDED(t_shown.dialog->lpVtbl->QueryInterface(t_shown.dialog, &WINDOW, (void **)&source))) {
        if (SUCCEEDED(source->lpVtbl->GetWindow(source, &window))) {
            EnumThreadWindows(GetCurrentThreadId(), cancel_dialog, (LPARAM)window);
        }
        source->lpVtbl->Release(source);
    }
}

static bool read_item(Files *job, IShellItem *item, Value *out) {
    wchar_t *path   = nullptr;
    HRESULT  result = item->lpVtbl->GetDisplayName(item, SIGDN_FILESYSPATH, &path);
    if (FAILED(result)) {
        return job_fail_os(&job->job, "choose", (uint32_t)result);
    }
    *out = value_text(path_plain(&job->job.arena, path));
    CoTaskMemFree(path);
    if (out->text.data == nullptr) {
        return job_fail(&job->job, "no_memory", "choose", "no memory for a path");
    }
    Error   before = job->job.error;
    Choice *choice = fs_choose(&job->job, out->text, job->kind == FILES_FOLDER);
    job->job.error = before; // The path is right in any case. Whoever opens it will hear what is wrong
    if (choice != nullptr) {
        choice->next = job->chosen;
        job->chosen  = choice;
    }
    return true;
}

static void read_several(Files *job, IFileOpenDialog *dialog) {
    IShellItemArray *items  = nullptr;
    DWORD            count  = 0;
    HRESULT          result = dialog->lpVtbl->GetResults(dialog, &items);
    if (SUCCEEDED(result)) {
        result        = items->lpVtbl->GetCount(items, &count);
        Value *values = SUCCEEDED(result) ? job_values(&job->job, count) : nullptr;
        bool   ok     = values != nullptr;
        for (DWORD i = 0; i < count && ok; i++) {
            IShellItem *item = nullptr;
            ok               = SUCCEEDED(items->lpVtbl->GetItemAt(items, i, &item)) && read_item(job, item, &values[i]);
            if (item != nullptr) {
                item->lpVtbl->Release(item);
            }
        }
        items->lpVtbl->Release(items);
        job->job.result = value_list(VALUE_LIST, values, count);
    }
    if (FAILED(result)) {
        job_fail_os(&job->job, "choose", (uint32_t)result);
    }
}

static void set_up(const Files *job, IFileDialog *dialog) {
    static const GUID ITEM  = { 0x43826d1e, 0xe718, 0x42ee, { 0xbc, 0x55, 0xa1, 0xe2, 0x61, 0xc3, 0x7b, 0xfe } };
    DWORD             flags = 0;
    IShellItem       *start = nullptr;
    dialog->lpVtbl->GetOptions(dialog, &flags);
    flags |= FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | (job->is_several ? FOS_ALLOWMULTISELECT : 0) |
             (job->kind == FILES_FOLDER ? FOS_PICKFOLDERS : 0);
    dialog->lpVtbl->SetOptions(dialog, flags);
    if (job->title != nullptr) {
        dialog->lpVtbl->SetTitle(dialog, job->title);
    }
    if (job->name != nullptr) {
        dialog->lpVtbl->SetFileName(dialog, job->name);
    }
    if (job->type_count > 0 && job->kind != FILES_FOLDER) {
        dialog->lpVtbl->SetFileTypes(dialog, job->type_count, job->types);
        if (job->kind == FILES_SAVE && wcsncmp(job->types[0].pszSpec, L"*.", 2) == 0) {
            // Added to a name without one, and replaced when the user chooses another type
            wchar_t ending[32];
            wcsncpy(ending, job->types[0].pszSpec + 2, 31);
            ending[31]                     = 0;
            ending[wcscspn(ending, L";*")] = 0;
            dialog->lpVtbl->SetDefaultExtension(dialog, ending);
        }
    }
    // A folder that does not exist is no reason to show nothing
    if (job->folder != nullptr &&
        SUCCEEDED(SHCreateItemFromParsingName(job->folder, nullptr, &ITEM, (void **)&start))) {
        dialog->lpVtbl->SetFolder(dialog, start);
        start->lpVtbl->Release(start);
    }
}

static void show_files(Files *job) {
    static const GUID OPEN    = { 0xdc1c5a9c, 0xe88a, 0x4dde, { 0xa5, 0xa1, 0x60, 0xf8, 0x2a, 0x20, 0xae, 0xf7 } };
    static const GUID SAVE    = { 0xc0b4e2f3, 0xba21, 0x4773, { 0x8d, 0xba, 0x33, 0x5e, 0xc9, 0x46, 0xeb, 0x8b } };
    static const GUID OPEN_ID = { 0xd57c7288, 0xd4ad, 0x4768, { 0xbe, 0x02, 0x9d, 0x96, 0x95, 0x32, 0xd9, 0x60 } };
    static const GUID SAVE_ID = { 0x84bccd23, 0x5fde, 0x4cdb, { 0xae, 0xa4, 0xaf, 0x64, 0xb8, 0x3d, 0x78, 0xab } };
    bool              is_save = job->kind == FILES_SAVE;
    IFileDialog      *dialog  = nullptr;
    HRESULT           result  = CoCreateInstance(is_save ? &SAVE : &OPEN, nullptr, CLSCTX_INPROC_SERVER,
                                                 is_save ? &SAVE_ID : &OPEN_ID, (void **)&dialog);
    if (FAILED(result)) {
        job_fail_os(&job->job, "choose", (uint32_t)result);
        return;
    }
    set_up(job, dialog);
    t_shown.job    = job;
    t_shown.dialog = dialog;
    UINT_PTR timer = SetTimer(nullptr, 0, CHECK_MS, check_files);
    result = job_is_stopped(&job->job) ? HRESULT_FROM_WIN32(ERROR_CANCELLED) : dialog->lpVtbl->Show(dialog, job->owner);
    KillTimer(nullptr, timer);
    if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
        if (job->kind == FILES_OPEN) {
            job->job.result = value_list(VALUE_LIST, nullptr, 0);
        }
    } else if (FAILED(result)) {
        job_fail_os(&job->job, "choose", (uint32_t)result);
    } else if (job->kind == FILES_OPEN) {
        read_several(job, (IFileOpenDialog *)dialog);
    } else {
        IShellItem *item = nullptr;
        result           = dialog->lpVtbl->GetResult(dialog, &item);
        if (SUCCEEDED(result)) {
            read_item(job, item, &job->job.result);
            item->lpVtbl->Release(item);
        } else {
            job_fail_os(&job->job, "choose", (uint32_t)result);
        }
    }
    dialog->lpVtbl->Release(dialog);
}

static void files_work(Job *base) {
    HRESULT started = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (SUCCEEDED(started)) {
        show_files((Files *)base);
        CoUninitialize();
    } else {
        job_fail_os(base, "choose", (uint32_t)started);
    }
}

// "*.png;*.jpg"
static wchar_t *join_patterns(Job *job, const Value *patterns) {
    Error    error  = {};
    wchar_t *joined = job_wide(job, text_of(""));
    for (size_t i = 0; i < patterns->list.count && joined != nullptr; i++) {
        const wchar_t *pattern = wide_from(&job->arena, patterns->list.items[i].text, &error);
        joined =
            pattern != nullptr ? wide_format(&job->arena, L"%ls%ls%ls", joined, i > 0 ? L";" : L"", pattern) : nullptr;
    }
    if (joined == nullptr) {
        job_fail(job, "invalid", "choose", "%s", error.code != nullptr ? error.message : "no memory for the patterns");
    }
    return joined;
}

static CallStatus files_finish(Job *base, Call *call) {
    for (const Choice *choice = ((const Files *)base)->chosen; choice != nullptr; choice = choice->next) {
        if (!fs_keep_choice(call->app, choice)) {
            return call_fail(call, "no_memory", "choose", "no memory for another file");
        }
    }
    call->result = base->result;
    return CALL_OK;
}

static CallStatus choose(Call *call, HWND owner, FilesKind kind) {
    enum { TITLE, FOLDER, NAME, TYPES, SEVERAL };
    static const Value NOTHING[5] = {};
    const Value       *fields     = call->arguments[0].kind == VALUE_RECORD ? call->arguments[0].list.items : NOTHING;
    if (fields[TYPES].kind == VALUE_LIST && fields[TYPES].list.count > (size_t)TYPES_MAX) {
        return call_misuse(call, "a dialog can have at most %d types", TYPES_MAX);
    }
    Files *job = job_create(call, sizeof(*job), files_work);
    if (job == nullptr) {
        return job_start(call, nullptr);
    }
    job->job.finish = files_finish;
    job->kind       = kind;
    job->owner      = owner;
    job->is_several = kind == FILES_OPEN && fields[SEVERAL].kind == VALUE_BOOLEAN && fields[SEVERAL].boolean;
    job->title      = fields[TITLE].kind == VALUE_TEXT ? job_wide(&job->job, fields[TITLE].text) : nullptr;
    job->folder     = fields[FOLDER].kind == VALUE_TEXT ? job_wide(&job->job, fields[FOLDER].text) : nullptr;
    job->name       = fields[NAME].kind == VALUE_TEXT ? job_wide(&job->job, fields[NAME].text) : nullptr;
    for (wchar_t *c = job->folder; c != nullptr && *c != 0; c++) { // The shell knows only this one
        *c = *c == L'/' ? L'\\' : *c;
    }
    for (size_t i = 0; fields[TYPES].kind == VALUE_LIST && i < fields[TYPES].list.count; i++) {
        const Value *type = fields[TYPES].list.items[i].list.items;
        job->types[job->type_count++] =
            (COMDLG_FILTERSPEC){ job_wide(&job->job, type[0].text), join_patterns(&job->job, &type[1]) };
    }
    return job_start(call, &job->job);
}

static CallStatus choose_anywhere(Call *call, HWND owner, FilesKind kind) {
    if (call->app->outside == nullptr) {
        return choose(call, owner, kind);
    }
    AllowSetForegroundWindow(ASFW_ANY); // The dialog comes from another process
    call->arguments[1] = owner != nullptr ? value_integer((int64_t)(intptr_t)owner) : (Value){};
    return remote_call(call, &DIALOG_MODULE.functions[kind]);
}

CallStatus dialog_open(Call *call, HWND owner) {
    return choose_anywhere(call, owner, FILES_OPEN);
}

CallStatus dialog_save(Call *call, HWND owner) {
    return choose_anywhere(call, owner, FILES_SAVE);
}

CallStatus dialog_folder(Call *call, HWND owner) {
    return choose_anywhere(call, owner, FILES_FOLDER);
}

// ---- In the broker

static CallStatus choose_for_app(Call *call, FilesKind kind) {
    HWND  owner = call->arguments[1].kind == VALUE_INTEGER ? (HWND)(intptr_t)call->arguments[1].integer : nullptr;
    DWORD id    = 0;
    // A dialog blocks its owner, so the app must not name a window of another program
    if (owner != nullptr && (GetWindowThreadProcessId(owner, &id) == 0 || id != call->app->served)) {
        return call_misuse(call, "this is no window of the app");
    }
    return choose(call, owner, kind);
}

static CallStatus open_for_app(Call *call) {
    return choose_for_app(call, FILES_OPEN);
}

static CallStatus save_for_app(Call *call) {
    return choose_for_app(call, FILES_SAVE);
}

static CallStatus folder_for_app(Call *call) {
    return choose_for_app(call, FILES_FOLDER);
}

// In the order of FilesKind
static const Function FUNCTIONS[] = {
    { "open", open_for_app, "options?: FileOptions, owner?: integer", "later string[] | error", nullptr, "Opens." },
    { "save", save_for_app, "options?: FileOptions, owner?: integer", "later string? | error", nullptr, "Saves." },
    { "folder", folder_for_app, "options?: FileOptions, owner?: integer", "later string? | error", nullptr, "Picks." },
};
static const RecordType RECORDS[] = {
    { "FileType", DIALOG_FILE_TYPE, "As in `ui`." },
    { "FileOptions", DIALOG_FILE, "As in `ui`." },
    {},
};

const Module DIALOG_MODULE = {
    .name           = "dialog",
    .help           = "The dialogs for files of `ui`, for an isolated app.",
    .records        = RECORDS,
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
