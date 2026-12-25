#include "base/wide.h"
#include "modules/modules.h"
#include "modules/program.h"
#include "platform/path.h"

#include <windows.h>

#include <shellapi.h>
#include <tlhelp32.h>

constexpr size_t OUTPUT_MAX   = 64 << 20;
constexpr size_t ERRORS_MAX   = 64 << 10;
constexpr size_t NAME_MAX     = 200;
constexpr int    SEARCHED_MAX = 1'024; // Characters of the path of a program that was found

static const char RUN[] = "process.run";

typedef struct {
    Job            job;
    PathBase       base;
    const Grant   *grant;
    Text           name;
    wchar_t       *command;
    ProgramRequest request;
    Text           folder;
    uint32_t       id;
} ProcessJob;

// ---- Which programs an app may start

static bool is_name(Text text) {
    bool ok = text.length > 0 && text.length <= NAME_MAX;
    for (size_t i = 0; i < text.length && ok; i++) {
        ok = (unsigned char)text.data[i] >= 0x20 && strchr("/\\:<>\"|?*", text.data[i]) == nullptr;
    }
    return ok;
}

static bool has_ending(Text name, const char *ending) {
    size_t length = strlen(ending);
    return name.length > length && _strnicmp(name.data + name.length - length, ending, length) == 0;
}

// "git" or "C:/tools/x.exe"
static bool check_program(Text text, Error *error) {
    return is_name(text) || path_check(text, error);
}

static bool same_program(Text a, Text b) {
    a.length -= has_ending(a, ".exe") ? 4 : 0;
    b.length -= has_ending(b, ".exe") ? 4 : 0;
    return a.length == b.length && _strnicmp(a.data, b.data, a.length) == 0;
}

static bool may_run(ProcessJob *job, const wchar_t *full) {
    if (job->grant != nullptr && job->grant->is_all) {
        return true;
    }
    for (size_t i = 0; job->grant != nullptr && i < job->grant->count; i++) {
        Text  value   = job->grant->values[i];
        Error ignored = {};
        if (is_name(value) != (full == nullptr)) {
            continue; // A name does not allow any file that is called the same
        }
        const wchar_t *granted = full != nullptr ? path_expand(&job->job.arena, &job->base, value, &ignored) : nullptr;
        if (full != nullptr ? granted != nullptr && _wcsicmp(full, granted) == 0 : same_program(job->name, value)) {
            return true;
        }
    }
    return job_fail(&job->job, "denied", "run", "'%s' in app.toml does not list %s", RUN, job->name.data);
}

// Only in the folders of PATH. Windows itself would first look in the current folder and in ours
static const wchar_t *search(ProcessJob *job) {
    DWORD          length = GetEnvironmentVariableW(L"PATH", nullptr, 0);
    wchar_t       *paths  = job_push(&job->job, ((size_t)length + 1) * sizeof(wchar_t), alignof(wchar_t));
    wchar_t       *found  = job_push(&job->job, SEARCHED_MAX * sizeof(wchar_t), alignof(wchar_t));
    const wchar_t *name   = job_wide(&job->job, job->name);
    if (paths == nullptr || found == nullptr || name == nullptr) {
        return nullptr;
    }
    GetEnvironmentVariableW(L"PATH", paths, length + 1);
    length = SearchPathW(paths, name, L".exe", SEARCHED_MAX, found, nullptr);
    if (length == 0 || length >= SEARCHED_MAX || found[1] != L':') {
        job_fail(&job->job, "not_found", "run", "there is no program %s in the folders of PATH", job->name.data);
        return nullptr;
    }
    return found;
}

static bool find_program(ProcessJob *job) {
    if (is_name(job->name)) {
        job->request.program = may_run(job, nullptr) ? search(job) : nullptr;
    } else {
        const wchar_t *full = path_expand(&job->job.arena, &job->base, job->name, &job->job.error);
        if (full == nullptr || !may_run(job, full)) {
            return false;
        }
        Text plain           = path_plain(&job->job.arena, full); // Many programs do not know the other form
        job->request.program = plain.data != nullptr ? job_wide(&job->job, plain) : nullptr;
    }
    if (job->request.program == nullptr) {
        return false;
    }
    const wchar_t *ending = wcsrchr(job->request.program, L'.');
    if (ending == nullptr || (_wcsicmp(ending, L".exe") != 0 && _wcsicmp(ending, L".com") != 0)) {
        // Windows would run a .bat file with cmd.exe, which reads the arguments in a way of its own
        return job_fail(&job->job, "invalid", "run", "%s is no .exe. Run the program that opens it, such as cmd",
                        job->name.data);
    }
    if (job->folder.data != nullptr) {
        const wchar_t *folder = path_expand(&job->job.arena, &job->base, job->folder, &job->job.error);
        Text           plain  = folder != nullptr ? path_plain(&job->job.arena, folder) : (Text){};
        job->request.folder   = plain.data != nullptr ? job_wide(&job->job, plain) : nullptr;
        return job->request.folder != nullptr;
    }
    return true;
}

// ---- Work

static void run_work(Job *base) {
    ProcessJob   *job = (ProcessJob *)base;
    ProgramResult result;
    Value        *fields = job_values(base, 3);
    if (fields != nullptr && find_program(job) && program_run(base, &job->request, &result)) {
        fields[0]    = value_integer(result.code);
        fields[1]    = job_take_block(base, result.output);
        fields[2]    = value_text(result.errors);
        base->result = value_list(VALUE_RECORD, fields, 3);
    }
}

static void start_work(Job *base) {
    ProcessJob         *job     = (ProcessJob *)base;
    STARTUPINFOW        startup = { .cb = sizeof(startup) };
    PROCESS_INFORMATION info;
    if (!find_program(job)) {
        return;
    }
    if (!CreateProcessW(job->request.program, job->request.command, nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE,
                        nullptr, job->request.folder, &startup, &info)) {
        job_fail_os(base, "start", GetLastError());
        return;
    }
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
    base->result = value_integer(info.dwProcessId);
}

static void list_work(Job *base) {
    constexpr size_t FIRST = 512;
    PROCESSENTRY32W  entry = { .dwSize = sizeof(entry) };
    HANDLE           all   = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    size_t           count = 0, cap = FIRST;
    if (all == INVALID_HANDLE_VALUE) {
        job_fail_os(base, "list", GetLastError());
        return;
    }
    Value *items = job_values(base, cap);
    for (BOOL more = Process32FirstW(all, &entry); more && base->error.code == nullptr;
         more      = Process32NextW(all, &entry)) {
        Value *fields = job_values(base, 3);
        if (count == cap) {
            Value *larger = job_values(base, cap * 2);
            if (larger != nullptr) {
                memcpy(larger, items, count * sizeof(Value));
            }
            items = larger;
            cap *= 2;
        }
        if (items != nullptr && fields != nullptr) {
            fields[0]      = value_integer(entry.th32ProcessID);
            fields[1]      = value_text(job_text(base, entry.szExeFile, wcslen(entry.szExeFile)));
            fields[2]      = value_integer(entry.th32ParentProcessID);
            items[count++] = value_list(VALUE_RECORD, fields, 3);
        }
    }
    CloseHandle(all);
    base->result = value_list(VALUE_LIST, items, count);
}

static void stop_work(Job *base) {
    DWORD  id      = ((ProcessJob *)base)->id;
    HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, id);
    if (process == nullptr) {
        DWORD os = GetLastError();
        if (os == ERROR_INVALID_PARAMETER) { // As Windows says it
            job_fail(base, "not_found", "stop", "there is no process %lu", id);
        } else {
            job_fail_os(base, "stop", os);
        }
        return;
    }
    if (WaitForSingleObject(process, 0) == WAIT_OBJECT_0) { // Ended, but somebody still holds on to it
        job_fail(base, "not_found", "stop", "there is no process %lu", id);
    } else if (!TerminateProcess(process, 1)) {
        job_fail_os(base, "stop", GetLastError());
    }
    CloseHandle(process);
}

static void open_work(Job *base) {
    ProcessJob       *job  = (ProcessJob *)base;
    const wchar_t    *url  = job_wide(base, job->name);
    HRESULT           com  = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    SHELLEXECUTEINFOW info = { .cbSize = sizeof(info),
                               .fMask  = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI,
                               .lpVerb = L"open",
                               .lpFile = url,
                               .nShow  = SW_SHOWNORMAL };
    if (url != nullptr && !ShellExecuteExW(&info)) {
        job_fail_os(base, "open", GetLastError());
    }
    if (SUCCEEDED(com)) {
        CoUninitialize();
    }
}

// ---- Functions

static ProcessJob *create(Call *call, void (*work)(Job *)) {
    ProcessJob *job = job_create(call, sizeof(*job), work);
    if (job != nullptr) {
        job->base  = (PathBase){ .app_name = call->app->package->name, .app_folder = call->app->package->folder };
        job->grant = app_grant(call->app, RUN);
    }
    return job;
}

static CallStatus start(Call *call, ProcessJob *job) {
    return job_start(call, job != nullptr ? &job->job : nullptr);
}

enum { OPTION_FOLDER, OPTION_INPUT, OPTION_TIMEOUT };

static CallStatus prepare(Call *call, void (*work)(Job *)) {
    const Value *arguments = &call->arguments[1], *options = &call->arguments[2];
    Text         program = call->arguments[0].text;
    if (!check_program(program, &call->error)) {
        return CALL_FAILED;
    }
    if (options->kind != VALUE_NONE && options->list.items[OPTION_TIMEOUT].kind != VALUE_NONE &&
        !(options->list.items[OPTION_TIMEOUT].number > 0 && options->list.items[OPTION_TIMEOUT].number < 1e9)) {
        return call_misuse(call, "%g is no time limit", options->list.items[OPTION_TIMEOUT].number);
    }
    ProcessJob *job = create(call, work);
    if (job != nullptr) {
        size_t count = arguments->kind != VALUE_NONE ? arguments->list.count : 0;
        job->name    = job_copy(&job->job, program);
        job->request = (ProgramRequest){ .command = program_command(&job->job, program, arguments->list.items, count),
                                         .output_max = OUTPUT_MAX,
                                         .errors_max = ERRORS_MAX };
        if (options->kind != VALUE_NONE) {
            const Value *option = options->list.items;
            job->folder =
                option[OPTION_FOLDER].kind != VALUE_NONE ? job_copy(&job->job, option[OPTION_FOLDER].text) : (Text){};
            if (option[OPTION_INPUT].kind != VALUE_NONE) {
                job->request.input = job_copy(&job->job, option[OPTION_INPUT].text);
            }
            if (option[OPTION_TIMEOUT].kind != VALUE_NONE) {
                job->request.timeout = option[OPTION_TIMEOUT].number;
            }
        }
    }
    return start(call, job);
}

static CallStatus process_run(Call *call) {
    return prepare(call, run_work);
}

static CallStatus process_start(Call *call) {
    Value folder = call->arguments[2];
    Value options[3];
    options[OPTION_FOLDER]  = folder;
    options[OPTION_INPUT]   = (Value){};
    options[OPTION_TIMEOUT] = (Value){};
    call->arguments[2]      = value_list(VALUE_RECORD, options, 3);
    return prepare(call, start_work);
}

static CallStatus process_list(Call *call) {
    return start(call, create(call, list_work));
}

static CallStatus process_stop(Call *call) {
    int64_t id = call->arguments[0].integer;
    if (id <= 4 || id > UINT32_MAX || id == GetCurrentProcessId()) { // 0 and 4 are Windows itself
        return call_misuse(call, "%lld is no process that can be stopped", (long long)id);
    }
    ProcessJob *job = create(call, stop_work);
    if (job != nullptr) {
        job->id = (uint32_t)id;
    }
    return start(call, job);
}

// Anything else that Windows can open may be a program
static bool is_address(Text text) {
    bool ok = text.length <= 2'000 && (text_starts_with(text, "https://") || text_starts_with(text, "http://") ||
                                       text_starts_with(text, "mailto:"));
    for (size_t i = 0; i < text.length && ok; i++) {
        ok = text.data[i] > ' ' && text.data[i] < 127 && strchr("\"<>\\^`{|}", text.data[i]) == nullptr;
    }
    return ok;
}

static CallStatus process_open(Call *call) {
    if (!is_address(call->arguments[0].text)) {
        return call_fail(call, "invalid", "open",
                         "only addresses that start with https://, http:// or mailto: can be opened, with %%20 for "
                         "spaces and the like");
    }
    ProcessJob *job = create(call, open_work);
    if (job != nullptr) {
        job->name = job_copy(&job->job, call->arguments[0].text);
    }
    return start(call, job);
}

static const Function FUNCTIONS[] = {
    { "run", process_run, "program: string, arguments?: string[], options?: RunOptions", "later RunResult | error",
      nullptr,
      "Runs a program without a window until it ends. If the task is closed, the program ends too. `process.run` in "
      "app.toml has to list it. Quotes are not needed: each argument arrives as it is." },
    { "start", process_start, "program: string, arguments?: string[], folder?: string", "later integer | error",
      nullptr, "Starts a program that goes on by itself, and gives its process id. Needs `process.run`." },
    { "open", process_open, "url: string", "later error", "process.open",
      "Opens a website or a new mail in the program that the user has chosen for it." },
    { "list", process_list, "", "later ProcessInfo[] | error", "process.list", "Says which programs are running." },
    { "stop", process_stop, "id: integer", "later error", "process.stop",
      "Ends a program at once. It cannot save anything." },
};
static const RecordType RECORDS[] = {
    { "RunOptions", "folder?: string, input?: string, timeout?: number",
      "`folder` is where the program runs, `input` is what it reads, and `timeout` ends it after so many seconds." },
    { "RunResult", "code: integer, output: string, errors: string",
      "`code` is 0 if all went well, for most programs. `output` can have up to 64 MB. Of what the program wrote to "
      "standard error, `errors` has the first 64 KB." },
    { "ProcessInfo", "id: integer, name: string, parent: integer", "A program that is running." },
    {},
};
static const Scope SCOPES[] = {
    { RUN, check_program, "programs, by a name such as `git` that is found in the folders of PATH, or by a full path" },
    {},
};

const Module PROCESS_MODULE = {
    .name           = "process",
    .help           = "Other programs.",
    .records        = RECORDS,
    .scopes         = SCOPES,
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
