#include "base/wide.h"
#include "kernel/job.h"
#include "modules/modules.h"

#include <windows.h>

#include <stdlib.h>

constexpr size_t NAME_MAX   = 200;
constexpr size_t LINE_MAX   = 4 << 20;
constexpr DWORD  BUSY_MS    = 2'000; // How long to wait until the other program has time
constexpr DWORD  FIRST_SIZE = 4 << 10;

static const char CONNECT[] = "pipe.connect";

// Jobs may still use it when the script has closed it, so the last one frees it. Only `gone` is for them all: it is set
// when it is closed
typedef struct {
    App          *app;
    volatile LONG users;
    HANDLE        pipe, gone;
    bool          is_reading, is_writing; // Only for the main thread
    char         *data;                   // What was read, but not given out yet. Only for the job that reads
    size_t        start, end, cap;
} Pipe;

static void release(Pipe *pipe) {
    if (InterlockedDecrement(&pipe->users) > 0) {
        return;
    }
    if (pipe->pipe != INVALID_HANDLE_VALUE) {
        CloseHandle(pipe->pipe);
    }
    if (pipe->gone != nullptr) {
        CloseHandle(pipe->gone);
    }
    app_free(pipe->app, pipe->data, pipe->cap);
    app_free(pipe->app, pipe, sizeof(*pipe));
}

static void destroy(void *object) {
    SetEvent(((Pipe *)object)->gone);
    release(object);
}

static const ObjectType PIPE = { .name = "Pipe", .destroy = destroy };

typedef struct {
    Job          job;
    Pipe        *pipe;
    const Grant *grant;
    Text         text; // The name, or what to write
    double       timeout;
} PipeJob;

// ---- Waiting

// Ends what `started` began, or cancels it. Afterwards Windows no longer uses the memory
static bool complete(PipeJob *job, OVERLAPPED *overlapped, BOOL started, uint64_t deadline, DWORD *done) {
    Pipe *pipe = job->pipe;
    DWORD os   = started ? 0 : GetLastError();
    *done      = 0;
    if (!started && os != ERROR_IO_PENDING) {
        return job_fail_os(&job->job, "use", os);
    }
    HANDLE   handles[] = { overlapped->hEvent, job->job.stop, pipe->gone };
    uint64_t now       = GetTickCount64();
    DWORD    wait      = deadline == UINT64_MAX ? INFINITE : deadline > now ? (DWORD)(deadline - now) : 0;
    DWORD    ready     = WaitForMultipleObjects(3, handles, FALSE, wait);
    if (ready != WAIT_OBJECT_0) {
        CancelIoEx(pipe->pipe, overlapped);
    }
    BOOL ok = GetOverlappedResult(pipe->pipe, overlapped, done, TRUE); // It may have ended after all
    os      = GetLastError();
    if (ok || ready == WAIT_OBJECT_0) {
        return ok || job_fail_os(&job->job, "use", os);
    }
    return ready == WAIT_TIMEOUT ? job_fail(&job->job, "timeout", "use", "the other program did not answer in time")
           : ready == WAIT_OBJECT_0 + 2 ? job_fail(&job->job, "closed", "use", "the pipe was closed")
                                        : job_fail(&job->job, "cancelled", "use", "nobody waits for it");
}

static uint64_t deadline_of(const PipeJob *job) {
    return job->timeout > 0 ? GetTickCount64() + (uint64_t)(job->timeout * 1000) : UINT64_MAX;
}

// ---- Work

static bool covers(Text granted, Text name) {
    bool any = granted.length > 0 && granted.data[granted.length - 1] == '*';
    granted.length -= any;
    return (any ? name.length >= granted.length : name.length == granted.length) &&
           _strnicmp(granted.data, name.data, granted.length) == 0;
}

// Waits while the program is busy with somebody else
static HANDLE open_pipe(PipeJob *job, const wchar_t *name) {
    uint64_t deadline = GetTickCount64() + BUSY_MS;
    for (;;) {
        // The other program may learn who we are, but not act as us
        HANDLE pipe = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                  FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (pipe != INVALID_HANDLE_VALUE || GetLastError() != ERROR_PIPE_BUSY || GetTickCount64() >= deadline ||
            job_is_stopped(&job->job)) {
            return pipe;
        }
        WaitNamedPipeW(name, 50);
    }
}

static void connect_work(Job *base) {
    PipeJob *job  = (PipeJob *)base;
    Pipe    *pipe = job->pipe;
    bool     may  = job->grant != nullptr && job->grant->is_all;
    for (size_t i = 0; job->grant != nullptr && i < job->grant->count && !may; i++) {
        may = covers(job->grant->values[i], job->text);
    }
    if (!may) {
        job_fail(base, "denied", "connect", "'%s' in app.toml does not list %s", CONNECT, job->text.data);
        return;
    }
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    const wchar_t *name = job_wide(base, job->text);
    const wchar_t *here = name != nullptr ? wide_format(&base->arena, L"\\\\.\\pipe\\%ls-%lu", name, session) : nullptr;
    if (here == nullptr) {
        job_fail(base, "no_memory", "connect", "no memory for the name");
        return;
    }
    pipe->pipe = open_pipe(job, here);
    if (pipe->pipe == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_NOT_FOUND) {
        const wchar_t *plain = wide_format(&base->arena, L"\\\\.\\pipe\\%ls", name);
        pipe->pipe           = plain != nullptr ? open_pipe(job, plain) : INVALID_HANDLE_VALUE;
    }
    if (pipe->pipe == INVALID_HANDLE_VALUE) {
        DWORD os = GetLastError();
        if (os == ERROR_FILE_NOT_FOUND) {
            job_fail(base, "not_found", "connect", "no program listens at %s", job->text.data);
        } else {
            job_fail_os(base, "connect", os);
        }
        return;
    }
    ULONG server = 0; // So that it may come to the front, if we are there
    if (GetNamedPipeServerProcessId(pipe->pipe, &server)) {
        AllowSetForegroundWindow(server);
    }
}

static CallStatus connect_finish(Job *base, Call *call) {
    PipeJob *job  = (PipeJob *)base;
    Pipe    *pipe = job->pipe;
    job->pipe     = nullptr; // Belongs to the app now, also if this fails
    return call_return_object(call, &PIPE, pipe);
}

static void write_work(Job *base) {
    PipeJob   *job        = (PipeJob *)base;
    OVERLAPPED overlapped = { .hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr) };
    uint64_t   deadline   = deadline_of(job);
    bool       ok         = overlapped.hEvent != nullptr || job_fail_os(base, "write", GetLastError());
    for (size_t done = 0; ok && done < job->text.length;) {
        DWORD count, piece = job->text.length - done < 1 << 20 ? (DWORD)(job->text.length - done) : 1 << 20;
        ok = complete(job, &overlapped, WriteFile(job->pipe->pipe, job->text.data + done, piece, nullptr, &overlapped),
                      deadline, &count);
        done += count;
    }
    if (overlapped.hEvent != nullptr) {
        CloseHandle(overlapped.hEvent);
    }
}

// Room for more at the end, by moving what is there to the front or taking more memory
static bool make_room(PipeJob *job) {
    Pipe  *pipe  = job->pipe;
    size_t count = pipe->end - pipe->start;
    if (pipe->end < pipe->cap) {
        return true;
    }
    if (count > LINE_MAX) {
        return job_fail(&job->job, "too_large", "read", "a line has more than %zu MB", LINE_MAX >> 20);
    }
    if (pipe->start > 0 && count < pipe->cap / 2) {
        memmove(pipe->data, pipe->data + pipe->start, count);
    } else {
        size_t cap  = pipe->cap > 0 ? pipe->cap * 2 : FIRST_SIZE;
        char  *data = app_allocate(pipe->app, cap);
        if (data == nullptr) {
            return job_fail(&job->job, "no_memory", "read", "no memory for this line");
        }
        if (count > 0) {
            memcpy(data, pipe->data + pipe->start, count);
        }
        app_free(pipe->app, pipe->data, pipe->cap);
        pipe->data = data;
        pipe->cap  = cap;
    }
    pipe->start = 0;
    pipe->end   = count;
    return true;
}

// What was read stays in the pipe if the time is over, so the next one goes on there
static void read_work(Job *base) {
    PipeJob   *job        = (PipeJob *)base;
    Pipe      *pipe       = job->pipe;
    OVERLAPPED overlapped = { .hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr) };
    uint64_t   deadline   = deadline_of(job);
    size_t     searched   = 0;
    bool       ok         = overlapped.hEvent != nullptr || job_fail_os(base, "read", GetLastError());
    while (ok) {
        const char *start = pipe->data + pipe->start;
        size_t      count = pipe->end - pipe->start;
        const char *end   = count > searched ? memchr(start + searched, '\n', count - searched) : nullptr;
        if (end != nullptr) {
            size_t length = (size_t)(end - start);
            base->result  = value_text(job_copy(base, (Text){ start, length - (length > 0 && end[-1] == '\r') }));
            pipe->start += length + 1;
            break;
        }
        searched = count;
        DWORD done;
        ok = make_room(job) && complete(job, &overlapped,
                                        ReadFile(pipe->pipe, pipe->data + pipe->end, (DWORD)(pipe->cap - pipe->end),
                                                 nullptr, &overlapped),
                                        deadline, &done);
        pipe->end += ok ? done : 0;
    }
    if (overlapped.hEvent != nullptr) {
        CloseHandle(overlapped.hEvent);
    }
}

// On the main thread, at the end of every job
static void clean_connect(Job *base) {
    if (((PipeJob *)base)->pipe != nullptr) {
        release(((PipeJob *)base)->pipe);
    }
}

static void clean_read(Job *base) {
    ((PipeJob *)base)->pipe->is_reading = false;
    release(((PipeJob *)base)->pipe);
}

static void clean_write(Job *base) {
    ((PipeJob *)base)->pipe->is_writing = false;
    release(((PipeJob *)base)->pipe);
}

// ---- Functions

static bool is_name(Text text) {
    bool ok = text.length > 0 && text.length <= NAME_MAX;
    for (size_t i = 0; i < text.length && ok; i++) {
        ok = (unsigned char)text.data[i] >= 0x20 && strchr("\\/:<>\"|?*", text.data[i]) == nullptr;
    }
    return ok;
}

static bool check_name(Text text, Error *error) {
    Text name = text;
    name.length -= name.length > 1 && name.data[name.length - 1] == '*';
    return is_name(name) ||
           error_set(error, "invalid", "check", "'%s' is no name of a pipe, such as wmstack or termica-*", text.data);
}

static CallStatus pipe_connect(Call *call) {
    if (!is_name(call->arguments[0].text)) {
        return call_fail(call, "invalid", "connect", "a pipe has a plain name, such as wmstack");
    }
    PipeJob *job  = job_create(call, sizeof(*job), connect_work);
    Pipe    *pipe = job != nullptr ? app_allocate(call->app, sizeof(*pipe)) : nullptr;
    if (job != nullptr) {
        job->job.finish = connect_finish;
        job->job.clean  = clean_connect;
        job->grant      = app_grant(call->app, CONNECT);
        job->text       = job_copy(&job->job, call->arguments[0].text);
        job->pipe       = pipe;
        if (pipe != nullptr) {
            *pipe = (Pipe){ .app   = call->app,
                            .users = 1,
                            .pipe  = INVALID_HANDLE_VALUE,
                            .gone  = CreateEventW(nullptr, TRUE, FALSE, nullptr) };
        }
        if (pipe == nullptr || pipe->gone == nullptr) {
            job_fail(&job->job, "no_memory", "connect", "no memory for a pipe");
        }
    }
    return job_start(call, job != nullptr ? &job->job : nullptr);
}

// The seconds from this argument. False if they are none
static bool read_timeout(Call *call, int index, double *seconds) {
    *seconds = call->arguments[index].kind != VALUE_NONE ? call->arguments[index].number : 0;
    if (call->arguments[index].kind != VALUE_NONE && !(*seconds > 0 && *seconds < 1e6)) {
        call_misuse(call, "%g is no time limit", *seconds);
        return false;
    }
    return true;
}

static CallStatus start(Call *call, bool *is_busy, void (*work)(Job *), void (*clean)(Job *), double timeout) {
    PipeJob *job = job_create(call, sizeof(*job), work);
    if (job != nullptr) {
        job->pipe      = call->arguments[0].object;
        job->timeout   = timeout;
        job->job.clean = clean;
        InterlockedIncrement(&job->pipe->users);
        *is_busy = true;
        if (call->arguments[1].kind == VALUE_TEXT) {
            job->text = job_copy(&job->job, call->arguments[1].text);
        }
    }
    return job_start(call, job != nullptr ? &job->job : nullptr);
}

static CallStatus pipe_read_line(Call *call) {
    Pipe  *pipe = call->arguments[0].object;
    double timeout;
    if (!read_timeout(call, 1, &timeout)) {
        return CALL_MISUSE;
    }
    if (pipe->is_reading) {
        return call_misuse(call, "another task reads from this pipe already");
    }
    return start(call, &pipe->is_reading, read_work, clean_read, timeout);
}

static CallStatus pipe_write(Call *call) {
    Pipe  *pipe = call->arguments[0].object;
    double timeout;
    if (!read_timeout(call, 2, &timeout)) {
        return CALL_MISUSE;
    }
    if (pipe->is_writing) {
        return call_misuse(call, "another task writes to this pipe already");
    }
    return start(call, &pipe->is_writing, write_work, clean_write, timeout);
}

static const Function FUNCTIONS[] = {
    { "connect", pipe_connect, "name: string", "later Pipe | error", nullptr,
      "Connects to a program that listens at a named pipe. `pipe.connect` in app.toml has to list it. For `wmstack` it "
      "also finds `wmstack-1`, where 1 is the number of the session of this user." },
    { "Pipe:write", pipe_write, "text: string, timeout?: number", "later error", nullptr,
      "Sends text as it is. Most programs expect a line break at its end." },
    { "Pipe:read_line", pipe_read_line, "timeout?: number", "later string | error", nullptr,
      "Waits for a whole line and gives it without its line break. When the other program has gone, the error has the "
      "code `closed`. After `timeout` nothing is lost: the next call goes on." },
};
static const Scope SCOPES[] = {
    { CONNECT, check_name, "names of pipes, such as `wmstack`, or `termica-*` for all that begin like this" },
    {},
};

const Module PIPE_MODULE = {
    .name           = "pipe",
    .help           = "Talks to other programs on this PC, such as WMStack, brim and termica.",
    .types          = (const ObjectType *const[]){ &PIPE, nullptr },
    .scopes         = SCOPES,
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
