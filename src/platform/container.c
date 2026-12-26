#include "platform/container.h"

#include <windows.h>

#include <stdlib.h>
#include <userenv.h>

constexpr size_t LINE_MAX    = 32'768; // Of CreateProcess
constexpr int    HANDLES_MAX = 5;

// What programs and drivers need. The rest may hold secrets, such as keys for services
static const wchar_t *const VARIABLES[] = {
    L"ALLUSERSPROFILE",
    L"APPDATA",
    L"CommonProgramFiles",
    L"CommonProgramFiles(x86)",
    L"CommonProgramW6432",
    L"LOCALAPPDATA",
    L"NUMBER_OF_PROCESSORS",
    L"OS",
    L"PROCESSOR_ARCHITECTURE",
    L"PROCESSOR_IDENTIFIER",
    L"PROCESSOR_LEVEL",
    L"PROCESSOR_REVISION",
    L"ProgramData",
    L"ProgramFiles",
    L"ProgramFiles(x86)",
    L"ProgramW6432",
    L"SystemDrive",
    L"SystemRoot",
    L"TEMP",
    L"TMP",
    L"USERPROFILE",
    L"windir",
};

static bool is_allowed(const wchar_t *variable) {
    size_t length = wcscspn(variable, L"=");
    for (size_t i = 0; i < sizeof(VARIABLES) / sizeof(VARIABLES[0]); i++) {
        if (wcslen(VARIABLES[i]) == length && _wcsnicmp(variable, VARIABLES[i], length) == 0) {
            return true;
        }
    }
    return false;
}

// From malloc
static wchar_t *clean_environment(void) {
    wchar_t *all = GetEnvironmentStringsW(), *clean = nullptr;
    size_t   size = 0, used = 0;
    if (all == nullptr) {
        return nullptr;
    }
    while (all[size] != 0) {
        size += wcslen(all + size) + 1;
    }
    clean = calloc(size + 2, sizeof(wchar_t)); // Two zeros at the end
    for (const wchar_t *one = all; clean != nullptr && *one != 0; one += wcslen(one) + 1) {
        if (is_allowed(one)) {
            wcscpy(clean + used, one);
            used += wcslen(one) + 1;
        }
    }
    FreeEnvironmentStringsW(all);
    return clean;
}

// Only what needs no quoting inside of quotes: our own words, numbers and paths
static bool add_argument(wchar_t *line, size_t *used, const wchar_t *text) {
    size_t length = wcslen(text);
    if (*used + length + 4 > LINE_MAX || wcschr(text, L'"') != nullptr || (length > 0 && text[length - 1] == L'\\')) {
        return false;
    }
    *used += (size_t)swprintf(line + *used, LINE_MAX - *used, L"\"%ls\" ", text);
    return true;
}

static wchar_t *command_line(const wchar_t *program, const wchar_t *const *arguments) {
    wchar_t *line = malloc(LINE_MAX * sizeof(wchar_t));
    size_t   used = 0;
    bool     ok   = line != nullptr && add_argument(line, &used, program);
    for (; ok && *arguments != nullptr; arguments++) {
        ok = add_argument(line, &used, *arguments);
    }
    if (!ok) {
        free(line);
        return nullptr;
    }
    return line;
}

static PSID container_id(const ContainerOptions *options, Error *error) {
    PSID    id     = nullptr;
    HRESULT result = CreateAppContainerProfile(options->name, options->title, options->title, nullptr, 0, &id);
    if (result == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS)) {
        result = DeriveAppContainerSidFromAppContainerName(options->name, &id);
    }
    if (FAILED(result)) {
        error_set_os(error, "isolate", (uint32_t)result);
        return nullptr;
    }
    return id;
}

// The list that Windows wants. False: GetLastError
static bool fill_attributes(LPPROC_THREAD_ATTRIBUTE_LIST list, SECURITY_CAPABILITIES *capabilities, DWORD *children,
                            HANDLE *handles, size_t handle_count) {
    return (capabilities == nullptr ||
            (UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES, capabilities,
                                       sizeof(*capabilities), nullptr, nullptr) &&
             UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY, children, sizeof(*children),
                                       nullptr, nullptr))) &&
           (handle_count == 0 || UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles,
                                                           handle_count * sizeof(HANDLE), nullptr, nullptr));
}

static bool start_with(Container *container, const ContainerOptions *options, LPPROC_THREAD_ATTRIBUTE_LIST list,
                       SECURITY_CAPABILITIES *capabilities, const wchar_t *program, wchar_t *line,
                       wchar_t *environment) {
    DWORD          children = PROCESS_CREATION_CHILD_PROCESS_RESTRICTED;
    STARTUPINFOEXW start    = { .StartupInfo     = { .cb         = sizeof(start),
                                                     .dwFlags    = STARTF_USESTDHANDLES,
                                                     .hStdInput  = GetStdHandle(STD_INPUT_HANDLE),
                                                     .hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE),
                                                     .hStdError  = GetStdHandle(STD_ERROR_HANDLE) },
                                .lpAttributeList = list };
    HANDLE         wanted[] = { start.StartupInfo.hStdInput, start.StartupInfo.hStdOutput, start.StartupInfo.hStdError,
                                options->handles[0], options->handles[1] };
    HANDLE         handles[HANDLES_MAX];
    size_t         count = 0;
    wchar_t        folder[MAX_PATH];
    for (size_t i = 0; i < HANDLES_MAX; i++) {
        bool is_new = wanted[i] != nullptr && wanted[i] != INVALID_HANDLE_VALUE;
        for (size_t j = 0; j < count; j++) {
            is_new = is_new && handles[j] != wanted[i];
        }
        if (is_new && SetHandleInformation(wanted[i], HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT)) {
            handles[count++] = wanted[i];
        }
    }
    PROCESS_INFORMATION process = {};
    // The current folder stays open as long as the process runs, so it must not be one of the user
    bool ok = GetSystemDirectoryW(folder, MAX_PATH) != 0 &&
              fill_attributes(list, capabilities, &children, handles, count) &&
              CreateProcessW(program, line, nullptr, nullptr, count > 0,
                             EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT, environment,
                             folder, &start.StartupInfo, &process);
    if (!ok) {
        return false;
    }
    if (!AssignProcessToJobObject(container->job, process.hProcess) || ResumeThread(process.hThread) == (DWORD)-1) {
        DWORD os = GetLastError();
        TerminateProcess(process.hProcess, 1);
        CloseHandle(process.hProcess);
        CloseHandle(process.hThread);
        SetLastError(os);
        return false;
    }
    CloseHandle(process.hThread);
    container->process = process.hProcess;
    container->id      = process.dwProcessId;
    return true;
}

static bool start(Container *container, const ContainerOptions *options, SECURITY_CAPABILITIES *capabilities,
                  Error *error) {
    wchar_t *program     = malloc(LINE_MAX * sizeof(wchar_t));
    DWORD    length      = program != nullptr ? GetModuleFileNameW(nullptr, program, LINE_MAX) : 0;
    wchar_t *line        = length > 0 && length < LINE_MAX ? command_line(program, options->arguments) : nullptr;
    wchar_t *environment = options->is_open ? nullptr : clean_environment();
    SIZE_T   size        = 0;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = { .BasicLimitInformation.LimitFlags =
                                                        JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE };
    InitializeProcThreadAttributeList(nullptr, 3, 0, &size);
    LPPROC_THREAD_ATTRIBUTE_LIST list = malloc(size);
    container->job                    = CreateJobObjectW(nullptr, nullptr);
    bool ok =
        line != nullptr && list != nullptr && (options->is_open || environment != nullptr) && container->job != nullptr;
    if (!ok) {
        error_set(error, "failed", "isolate", "there is no memory for another process, or its arguments are wrong");
    } else {
        ok = SetInformationJobObject(container->job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) &&
             InitializeProcThreadAttributeList(list, 3, 0, &size);
        if (ok) {
            ok       = start_with(container, options, list, capabilities, program, line, environment);
            DWORD os = GetLastError();
            DeleteProcThreadAttributeList(list);
            SetLastError(os);
        }
        if (!ok) {
            error_set_os(error, "isolate", GetLastError());
        }
    }
    free(list);
    free(environment);
    free(line);
    free(program);
    return ok;
}

bool container_start(Container *container, const ContainerOptions *options, Error *error) {
    *container = (Container){};
    if (options->is_open) {
        return start(container, options, nullptr, error);
    }
    PSID id = container_id(options, error);
    if (id == nullptr) {
        return false;
    }
    typedef BOOL(WINAPI * Derive)(LPCWSTR, PSID **, DWORD *, PSID **, DWORD *);
    PSID              *groups = nullptr, *names = nullptr;
    DWORD              group_count = 0, name_count = 0;
    SID_AND_ATTRIBUTES microphone = {};
    HMODULE            library    = GetModuleHandleW(L"kernelbase.dll"); // No library for linking has it
    Derive             derive =
        library != nullptr ? (Derive)(void (*)(void))GetProcAddress(library, "DeriveCapabilitySidsFromName") : nullptr;
    if (options->has_microphone && derive != nullptr &&
        derive(L"microphone", &groups, &group_count, &names, &name_count) && name_count > 0) {
        microphone = (SID_AND_ATTRIBUTES){ .Sid = names[0], .Attributes = SE_GROUP_ENABLED };
    }
    SECURITY_CAPABILITIES capabilities = { .AppContainerSid = id,
                                           .Capabilities    = microphone.Sid != nullptr ? &microphone : nullptr,
                                           .CapabilityCount = microphone.Sid != nullptr };
    bool                  ok           = start(container, options, &capabilities, error);
    for (DWORD i = 0; i < group_count; i++) {
        LocalFree(groups[i]);
    }
    for (DWORD i = 0; i < name_count; i++) {
        LocalFree(names[i]);
    }
    LocalFree(groups);
    LocalFree(names);
    FreeSid(id);
    if (!ok) {
        container_close(container);
    }
    return ok;
}

void container_close(Container *container) {
    if (container->job != nullptr) {
        CloseHandle(container->job); // Which ends the process
    }
    if (container->process != nullptr) {
        CloseHandle(container->process);
    }
    *container = (Container){};
}

bool container_forget(const wchar_t *name) {
    return SUCCEEDED(DeleteAppContainerProfile(name));
}
