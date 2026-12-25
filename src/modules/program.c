#include "modules/program.h"

#include <stdio.h>
#include <windows.h>

constexpr DWORD  PIPE_SIZE   = 64 << 10;
constexpr DWORD  DRAIN_MS    = 200; // For the rest of the output, if what the program has started keeps it open
constexpr size_t COMMAND_MAX = 32'766;
constexpr size_t FIRST_SIZE  = 16 << 10;

// ---- The command line

typedef struct {
    wchar_t *text;
    size_t   length;
} Command;

static bool put(Command *command, wchar_t c, size_t count) {
    bool ok = count <= COMMAND_MAX - command->length;
    for (size_t i = 0; i < count && ok; i++) {
        command->text[command->length++] = c;
    }
    return ok;
}

// Backslashes count only before a quote, where each needs another one
static bool add_argument(Command *command, const wchar_t *argument) {
    bool   plain   = argument[0] != 0 && wcspbrk(argument, L" \t\n\v\"") == nullptr;
    size_t slashes = 0;
    bool   ok      = (command->length == 0 || put(command, L' ', 1)) && (plain || put(command, L'"', 1));
    for (; ok && *argument != 0; argument++) {
        ok      = (*argument != L'"' || put(command, L'\\', slashes + 1)) && put(command, *argument, 1);
        slashes = *argument == L'\\' ? slashes + 1 : 0;
    }
    return ok && (plain || (put(command, L'\\', slashes) && put(command, L'"', 1)));
}

wchar_t *program_command(Job *job, Text program, const Value *arguments, size_t count) {
    Command        command = { .text = job_push(job, (COMMAND_MAX + 1) * sizeof(wchar_t), alignof(wchar_t)) };
    const wchar_t *first   = job_wide(job, program);
    bool           ok      = command.text != nullptr && first != nullptr;
    if (ok && wcschr(first, L'"') != nullptr) {
        ok = job_fail(job, "invalid", "run", "the name of a program must not have a quote in it");
    }
    ok = ok && add_argument(&command, first);
    for (size_t i = 0; ok && i < count; i++) {
        const wchar_t *argument = job_wide(job, arguments[i].text);
        if (argument == nullptr) {
            return nullptr;
        }
        ok = add_argument(&command, argument) || job_fail(job, "too_large", "run", "the arguments are too long");
    }
    return ok ? command.text : nullptr;
}

// ---- Pipes

// One end of a pipe, for which we can wait. CreatePipe makes only ones that cannot
typedef struct {
    HANDLE     pipe;
    OVERLAPPED overlapped;
    bool       is_pending;
} Stream;

static bool open_stream(Stream *stream, bool to_program, HANDLE *theirs) {
    static LONG         number;
    wchar_t             name[64];
    SECURITY_ATTRIBUTES inherit = { .nLength = sizeof(inherit), .bInheritHandle = TRUE };
    swprintf(name, 64, L"\\\\.\\pipe\\lunette-program-%lu-%ld", GetCurrentProcessId(), InterlockedIncrement(&number));
    DWORD mode         = (to_program ? PIPE_ACCESS_OUTBOUND : PIPE_ACCESS_INBOUND) | FILE_FLAG_OVERLAPPED;
    stream->overlapped = (OVERLAPPED){ .hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr) };
    stream->pipe = CreateNamedPipeW(name, mode | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                    PIPE_TYPE_BYTE | PIPE_REJECT_REMOTE_CLIENTS, 1, PIPE_SIZE, PIPE_SIZE, 0, nullptr);
    if (stream->pipe != INVALID_HANDLE_VALUE) {
        *theirs = CreateFileW(name, to_program ? GENERIC_READ : GENERIC_WRITE, 0, &inherit, OPEN_EXISTING, 0, nullptr);
    }
    return stream->overlapped.hEvent != nullptr && *theirs != INVALID_HANDLE_VALUE;
}

// Afterwards Windows no longer uses the memory of what was going on
static void close_stream(Stream *stream) {
    if (stream->pipe != INVALID_HANDLE_VALUE) {
        if (stream->is_pending) {
            DWORD ignored;
            CancelIoEx(stream->pipe, &stream->overlapped);
            GetOverlappedResult(stream->pipe, &stream->overlapped, &ignored, TRUE);
            stream->is_pending = false;
        }
        CloseHandle(stream->pipe);
        stream->pipe = INVALID_HANDLE_VALUE;
    }
}

static void close_handle(HANDLE handle) {
    if (handle != nullptr && handle != INVALID_HANDLE_VALUE) {
        CloseHandle(handle);
    }
}

// ---- The program

enum { TO_INPUT, OUTPUT, ERRORS, STREAMS };

typedef struct {
    Job                  *job;
    const ProgramRequest *request;
    HANDLE                group; // A job object of Windows: the program and all that it starts
    PROCESS_INFORMATION   info;
    Stream                streams[STREAMS];
    HANDLE                theirs[STREAMS];
    size_t                written, output, errors;
    char                 *errors_text, *ignored; // Where the end of a long text goes
} Program;

// Closing the group ends the programs in it. That also happens if we end
static bool limit_group(HANDLE group, bool end_all) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
    limits.BasicLimitInformation.LimitFlags     = end_all ? JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE : 0;
    return SetInformationJobObject(group, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
}

// It inherits only these three, so that it cannot hold on to anything else of ours
static bool create_process(Program *program) {
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    LPPROC_THREAD_ATTRIBUTE_LIST list = job_push(program->job, size, alignof(max_align_t));
    if (list == nullptr || !InitializeProcThreadAttributeList(list, 1, 0, &size)) {
        return false;
    }
    STARTUPINFOEXW startup = {
        .StartupInfo     = { .cb         = sizeof(startup),
                             .dwFlags    = STARTF_USESTDHANDLES,
                             .hStdInput  = program->theirs[TO_INPUT],
                             .hStdOutput = program->theirs[OUTPUT],
                             .hStdError  = program->theirs[ERRORS] },
        .lpAttributeList = list,
    };
    // Suspended, so that it is in its group before it can start anything
    bool  ok = UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, program->theirs,
                                         sizeof(program->theirs), nullptr, nullptr) &&
               CreateProcessW(program->request->program, program->request->command, nullptr, nullptr, TRUE,
                              CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                              program->request->folder, &startup.StartupInfo, &program->info);
    DWORD os = GetLastError();
    DeleteProcThreadAttributeList(list);
    SetLastError(os);
    return ok;
}

static bool start(Program *program) {
    program->group = CreateJobObjectW(nullptr, nullptr);
    bool ok        = program->group != nullptr && limit_group(program->group, true);
    for (int i = 0; i < STREAMS; i++) {
        ok = ok && open_stream(&program->streams[i], i == TO_INPUT, &program->theirs[i]);
    }
    ok = ok && create_process(program);
    if (ok && !AssignProcessToJobObject(program->group, program->info.hProcess)) {
        DWORD os = GetLastError();
        TerminateProcess(program->info.hProcess, 1);
        SetLastError(os);
        ok = false;
    }
    if (!ok) {
        job_fail_os(program->job, "run", GetLastError());
    }
    for (int i = 0; i < STREAMS; i++) {
        close_handle(program->theirs[i]); // Or reading would never end
    }
    if (ok) {
        ResumeThread(program->info.hThread);
    }
    return ok;
}

// Starts the next piece. The pipe is closed when there is none
static bool begin(Program *program, int which) {
    const ProgramRequest *request = program->request;
    Stream               *stream  = &program->streams[which];
    char                 *place   = nullptr;
    size_t                room    = 0;
    BOOL                  started;
    if (which == TO_INPUT) {
        room  = request->input.length - program->written;
        place = (char *)request->input.data + program->written;
    } else if (which == ERRORS) {
        bool is_full = program->errors == request->errors_max;
        room         = is_full ? PIPE_SIZE : request->errors_max - program->errors;
        place        = is_full ? program->ignored : program->errors_text + program->errors;
    } else {
        size_t have = program->job->block_size > 0 ? program->job->block_size - 1 : 0;
        if (program->output == have) {
            size_t next = have == 0 ? FIRST_SIZE : have * 2;
            next        = next > request->output_max + 1 ? request->output_max + 1 : next; // To notice what is too much
            if (program->output > request->output_max) {
                return job_fail(program->job, "too_large", "run", "the program wrote more than %zu MB",
                                request->output_max >> 20);
            }
            if (!job_grow(program->job, next)) {
                return false;
            }
            have = next;
        }
        room  = have - program->output;
        place = program->job->block + program->output;
    }
    if (room == 0) {
        close_stream(stream);
        return true;
    }
    DWORD count = room < PIPE_SIZE ? (DWORD)room : PIPE_SIZE;
    started     = which == TO_INPUT ? WriteFile(stream->pipe, place, count, nullptr, &stream->overlapped)
                                    : ReadFile(stream->pipe, place, count, nullptr, &stream->overlapped);
    if (!started && GetLastError() != ERROR_IO_PENDING) {
        close_stream(stream); // The program has closed its end
        return true;
    }
    stream->is_pending = true;
    return true;
}

static void end(Program *program, int which) {
    Stream *stream     = &program->streams[which];
    DWORD   count      = 0;
    stream->is_pending = false;
    if (!GetOverlappedResult(stream->pipe, &stream->overlapped, &count, FALSE)) {
        close_stream(stream);
        return;
    }
    program->written += which == TO_INPUT ? count : 0;
    program->output += which == OUTPUT ? count : 0;
    program->errors += which == ERRORS && program->errors < program->request->errors_max ? count : 0;
}

static uint64_t now_ms(void) {
    return GetTickCount64();
}

// As long as Windows can wait without "forever"
static DWORD duration(uint64_t ms) {
    return ms < INFINITE ? (DWORD)ms : INFINITE - 1;
}

static bool talk(Program *program) {
    double   seconds    = program->request->timeout;
    uint64_t deadline   = seconds > 0 ? now_ms() + (uint64_t)(seconds * 1000) : UINT64_MAX;
    uint64_t end_at     = UINT64_MAX; // Of the drain
    bool     is_running = true;
    for (;;) {
        HANDLE handles[STREAMS + 2] = { program->job->stop };
        int    which[STREAMS + 2]   = { -1 };
        DWORD  count                = 1;
        for (int i = 0; i < STREAMS; i++) {
            Stream *stream = &program->streams[i];
            if (stream->pipe != INVALID_HANDLE_VALUE && !stream->is_pending && !begin(program, i)) {
                return false;
            }
            if (stream->is_pending) {
                which[count]     = i;
                handles[count++] = stream->overlapped.hEvent;
            }
        }
        bool has_output = program->streams[OUTPUT].is_pending || program->streams[ERRORS].is_pending;
        if (!is_running && !has_output) {
            return true;
        }
        if (is_running) {
            which[count]     = STREAMS;
            handles[count++] = program->info.hProcess;
        }
        uint64_t now = now_ms(), until = end_at < deadline ? end_at : deadline;
        DWORD    wait  = until == UINT64_MAX ? INFINITE : until > now ? duration(until - now) : 0;
        DWORD    ready = WaitForMultipleObjects(count, handles, FALSE, wait);
        if (ready == WAIT_OBJECT_0) {
            return job_fail(program->job, "cancelled", "run", "nobody waits for it");
        }
        if (ready == WAIT_TIMEOUT && !is_running) {
            return true; // What it has started keeps the output open, and may go on
        }
        if (ready == WAIT_TIMEOUT) {
            if (wait == INFINITE - 1) {
                continue;
            }
            return job_fail(program->job, "timeout", "run", "the program did not end within %g seconds", seconds);
        }
        if (ready >= WAIT_OBJECT_0 + count) {
            return job_fail_os(program->job, "run", GetLastError());
        }
        if (which[ready] == STREAMS) {
            is_running = false;
            end_at     = now_ms() + DRAIN_MS;
        } else {
            end(program, which[ready]);
        }
    }
}

bool program_run(Job *job, const ProgramRequest *request, ProgramResult *result) {
    DWORD   code    = 0;
    Program program = { .job = job, .request = request };
    for (int i = 0; i < STREAMS; i++) {
        program.streams[i].pipe = program.theirs[i] = INVALID_HANDLE_VALUE;
    }
    program.errors_text = job_push(job, request->errors_max, 1);
    program.ignored     = job_push(job, PIPE_SIZE, 1);
    bool ok = program.errors_text != nullptr && program.ignored != nullptr && start(&program) && talk(&program);
    for (int i = 0; i < STREAMS; i++) {
        close_stream(&program.streams[i]);
        close_handle(program.streams[i].overlapped.hEvent);
    }
    ok = ok && (GetExitCodeProcess(program.info.hProcess, &code) || job_fail_os(job, "run", GetLastError()));
    if (ok) {
        limit_group(program.group, false); // What it has started may go on
    }
    close_handle(program.group);
    close_handle(program.info.hThread);
    close_handle(program.info.hProcess);
    *result =
        (ProgramResult){ .code = code, .output = program.output, .errors = { program.errors_text, program.errors } };
    return ok;
}
