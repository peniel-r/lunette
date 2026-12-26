#include "base/wide.h"
#include "modules/channel.h"
#include "modules/modules.h"

constexpr size_t NAME_MAX = 200;
constexpr DWORD  BUSY_MS  = 2'000; // How long to wait until the other program has time

static const char CONNECT[] = "pipe.connect";

static const ObjectType PIPE = { .name = "Pipe", .destroy = channel_destroy };

// ---- Work

static bool covers(Text granted, Text name) {
    bool any = granted.length > 0 && granted.data[granted.length - 1] == '*';
    granted.length -= any;
    return (any ? name.length >= granted.length : name.length == granted.length) &&
           _strnicmp(granted.data, name.data, granted.length) == 0;
}

// Waits while the program is busy with somebody else
static HANDLE open_pipe(ChannelJob *job, const wchar_t *name) {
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
    ChannelJob *job  = (ChannelJob *)base;
    HANDLE     *pipe = &job->channel->handle;
    bool        may  = job->grant != nullptr && job->grant->is_all;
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
    *pipe = open_pipe(job, here);
    if (*pipe == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_NOT_FOUND) {
        const wchar_t *plain = wide_format(&base->arena, L"\\\\.\\pipe\\%ls", name);
        *pipe                = plain != nullptr ? open_pipe(job, plain) : INVALID_HANDLE_VALUE;
    }
    if (*pipe == INVALID_HANDLE_VALUE) {
        DWORD os = GetLastError();
        if (os == ERROR_FILE_NOT_FOUND) {
            job_fail(base, "not_found", "connect", "no program listens at %s", job->text.data);
        } else {
            job_fail_os(base, "connect", os);
        }
        return;
    }
    ULONG server = 0; // So that it may come to the front, if we are there
    if (GetNamedPipeServerProcessId(*pipe, &server)) {
        AllowSetForegroundWindow(server);
    }
}

static CallStatus connect_finish(Job *job, Call *call) {
    return channel_opened(job, call, &PIPE);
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
    ChannelJob *job = channel_open(call, sizeof(*job), "pipe", CONNECT, connect_work);
    if (job != nullptr) {
        job->job.finish = connect_finish;
    }
    return job_start(call, job != nullptr ? &job->job : nullptr);
}

static const Function FUNCTIONS[] = {
    { "connect", pipe_connect, "name: string", "later Pipe | error", nullptr,
      "Connects to a program that listens at a named pipe. `pipe.connect` in app.toml has to list it. For `wmstack` it "
      "also finds `wmstack-1`, where 1 is the number of the session of this user." },
    { "Pipe:write", channel_write, "text: string, timeout?: number", "later error", nullptr,
      "Sends text as it is. Most programs expect a line break at its end." },
    { "Pipe:read_line", channel_read_line, "timeout?: number", "later string | error", nullptr,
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
