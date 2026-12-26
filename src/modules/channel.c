#include "modules/channel.h"

#include <string.h>

constexpr size_t LINE_MAX   = 4 << 20;
constexpr size_t READ_MAX   = 1 << 20; // At once
constexpr DWORD  FIRST_SIZE = 4 << 10;

Channel *channel_create(App *app, const char *noun) {
    Channel *channel = app_allocate(app, sizeof(*channel));
    if (channel == nullptr) {
        return nullptr;
    }
    *channel = (Channel){ .app    = app,
                          .noun   = noun,
                          .users  = 1,
                          .handle = INVALID_HANDLE_VALUE,
                          .gone   = CreateEventW(nullptr, TRUE, FALSE, nullptr) };
    if (channel->gone == nullptr) {
        app_free(app, channel, sizeof(*channel));
        return nullptr;
    }
    return channel;
}

static void release(Channel *channel) {
    if (InterlockedDecrement(&channel->users) > 0) {
        return;
    }
    if (channel->handle != INVALID_HANDLE_VALUE) {
        CloseHandle(channel->handle);
    }
    CloseHandle(channel->gone);
    app_free(channel->app, channel->data, channel->cap);
    app_free(channel->app, channel, sizeof(*channel));
}

void channel_destroy(void *object) {
    SetEvent(((Channel *)object)->gone);
    release(object);
}

// ---- Waiting

// Drivers disagree about what to say when their device is pulled out
static bool is_gone(DWORD os) {
    static const DWORD GONE[] = { ERROR_ACCESS_DENIED,     ERROR_BAD_COMMAND,    ERROR_GEN_FAILURE,
                                  ERROR_OPERATION_ABORTED, ERROR_FILE_NOT_FOUND, ERROR_DEVICE_NOT_CONNECTED,
                                  ERROR_DEVICE_REMOVED,    ERROR_NO_SUCH_DEVICE, ERROR_DEVICE_HARDWARE_ERROR,
                                  ERROR_DEV_NOT_EXIST };
    for (size_t i = 0; i < sizeof(GONE) / sizeof(GONE[0]); i++) {
        if (os == GONE[i]) {
            return true;
        }
    }
    return false;
}

static bool fail(ChannelJob *job, DWORD os) {
    return is_gone(os) ? job_fail(&job->job, "closed", "use", "the %s is gone", job->channel->noun)
                       : job_fail_os(&job->job, "use", os);
}

bool channel_complete(ChannelJob *job, BOOL started, uint64_t deadline, DWORD *done) {
    Channel *channel = job->channel;
    DWORD    os      = started ? 0 : GetLastError();
    *done            = 0;
    if (!started && os != ERROR_IO_PENDING) {
        return fail(job, os);
    }
    HANDLE   handles[] = { job->overlapped.hEvent, job->job.stop, channel->gone };
    uint64_t now       = GetTickCount64();
    DWORD    wait      = deadline == UINT64_MAX ? INFINITE : deadline > now ? (DWORD)(deadline - now) : 0;
    DWORD    ready     = WaitForMultipleObjects(3, handles, FALSE, wait);
    if (ready != WAIT_OBJECT_0) {
        CancelIoEx(channel->handle, &job->overlapped);
    }
    BOOL ok = GetOverlappedResult(channel->handle, &job->overlapped, done, TRUE); // It may have ended after all
    os      = GetLastError();
    if (ok || ready == WAIT_OBJECT_0) {
        return ok || fail(job, os);
    }
    return ready == WAIT_TIMEOUT
               ? job_fail(&job->job, "timeout", "use", "nothing came through the %s in time", channel->noun)
           : ready == WAIT_OBJECT_0 + 2 ? job_fail(&job->job, "closed", "use", "the %s was closed", channel->noun)
                                        : job_fail(&job->job, "cancelled", "use", "nobody waits for it");
}

bool channel_has_event(ChannelJob *job) {
    job->overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    return job->overlapped.hEvent != nullptr || job_fail_os(&job->job, "use", GetLastError());
}

uint64_t channel_deadline(const ChannelJob *job) {
    return job->timeout > 0 ? GetTickCount64() + (uint64_t)(job->timeout * 1000) : UINT64_MAX;
}

// ---- Work

static void write_work(Job *base) {
    ChannelJob *job      = (ChannelJob *)base;
    uint64_t    deadline = channel_deadline(job);
    bool        ok       = channel_has_event(job);
    for (size_t done = 0; ok && done < job->text.length;) {
        DWORD count, piece = job->text.length - done < 1 << 20 ? (DWORD)(job->text.length - done) : 1 << 20;
        ok = channel_complete(job,
                              WriteFile(job->channel->handle, job->text.data + done, piece, nullptr, &job->overlapped),
                              deadline, &count);
        done += count;
    }
}

// Room for more at the end, by moving what is there to the front or taking more memory
static bool make_room(ChannelJob *job) {
    Channel *channel = job->channel;
    size_t   count   = channel->end - channel->start;
    if (channel->end < channel->cap) {
        return true;
    }
    if (count > LINE_MAX) {
        return job_fail(&job->job, "too_large", "read", "a line has more than %zu MB", LINE_MAX >> 20);
    }
    if (channel->start > 0 && count < channel->cap / 2) {
        memmove(channel->data, channel->data + channel->start, count);
    } else {
        size_t cap  = channel->cap > 0 ? channel->cap * 2 : FIRST_SIZE;
        char  *data = app_allocate(channel->app, cap);
        if (data == nullptr) {
            return job_fail(&job->job, "no_memory", "read", "no memory for this line");
        }
        if (count > 0) {
            memcpy(data, channel->data + channel->start, count);
        }
        app_free(channel->app, channel->data, channel->cap);
        channel->data = data;
        channel->cap  = cap;
    }
    channel->start = 0;
    channel->end   = count;
    return true;
}

static bool read_more(ChannelJob *job, uint64_t deadline) {
    Channel *channel = job->channel;
    DWORD    done;
    bool     ok =
        make_room(job) && channel_complete(job,
                                           ReadFile(channel->handle, channel->data + channel->end,
                                                    (DWORD)(channel->cap - channel->end), nullptr, &job->overlapped),
                                           deadline, &done);
    channel->end += ok ? done : 0;
    return ok;
}

// What was read stays in the channel if the time is over, so the next one goes on there
static void read_line_work(Job *base) {
    ChannelJob *job      = (ChannelJob *)base;
    Channel    *channel  = job->channel;
    uint64_t    deadline = channel_deadline(job);
    size_t      searched = 0;
    bool        ok       = channel_has_event(job);
    while (ok) {
        const char *start = channel->data + channel->start;
        size_t      count = channel->end - channel->start;
        const char *end   = count > searched ? memchr(start + searched, '\n', count - searched) : nullptr;
        if (end != nullptr) {
            size_t length = (size_t)(end - start);
            base->result  = value_text(job_copy(base, (Text){ start, length - (length > 0 && end[-1] == '\r') }));
            channel->start += length + 1;
            break;
        }
        searched = count;
        ok       = read_more(job, deadline);
    }
}

static void read_work(Job *base) {
    ChannelJob *job      = (ChannelJob *)base;
    Channel    *channel  = job->channel;
    uint64_t    deadline = channel_deadline(job);
    bool        ok       = channel_has_event(job);
    while (ok && channel->start == channel->end) { // A port that has nothing yet may say so with 0 bytes
        ok = read_more(job, deadline);
    }
    if (ok) {
        size_t count = channel->end - channel->start < job->count ? channel->end - channel->start : job->count;
        base->result = value_text(job_copy(base, (Text){ channel->data + channel->start, count }));
        channel->start += count;
    }
}

// ---- Jobs. On the main thread

static void clean(Job *base) {
    ChannelJob *job = (ChannelJob *)base;
    if (job->overlapped.hEvent != nullptr) {
        CloseHandle(job->overlapped.hEvent);
    }
    if (job->channel != nullptr) {
        release(job->channel);
    }
}

static void clean_read(Job *base) {
    ((ChannelJob *)base)->channel->is_reading = false;
    clean(base);
}

static void clean_write(Job *base) {
    ((ChannelJob *)base)->channel->is_writing = false;
    clean(base);
}

ChannelJob *channel_open(Call *call, size_t size, const char *noun, const char *capability, void (*work)(Job *)) {
    ChannelJob *job = job_create(call, size, work);
    if (job != nullptr) {
        job->job.clean = clean;
        job->grant     = app_grant(call->app, capability);
        job->text      = job_copy(&job->job, call->arguments[0].text);
        job->channel   = channel_create(call->app, noun);
        if (job->channel == nullptr) {
            job_fail(&job->job, "no_memory", "open", "no memory for a %s", noun);
        }
    }
    return job;
}

CallStatus channel_opened(Job *base, Call *call, const ObjectType *type) {
    ChannelJob *job     = (ChannelJob *)base;
    Channel    *channel = job->channel;
    job->channel        = nullptr; // Belongs to the app now, also if this fails
    return call_return_object(call, type, channel);
}

CallStatus channel_start(Call *call, ChannelUse use, int timeout, void (*work)(Job *), Text text, size_t count) {
    static const struct {
        const char *verb;
        void (*clean)(Job *);
    } USES[]         = { [CHANNEL_USES]   = { "", clean },
                         [CHANNEL_READS]  = { "reads from", clean_read },
                         [CHANNEL_WRITES] = { "writes to", clean_write } };
    Channel *channel = call->arguments[0].object;
    bool    *is_busy = use == CHANNEL_READS    ? &channel->is_reading
                       : use == CHANNEL_WRITES ? &channel->is_writing
                                               : nullptr;
    double   seconds = 0;
    if (timeout > 0 && call->arguments[timeout].kind != VALUE_NONE) {
        seconds = call->arguments[timeout].number;
        if (!(seconds > 0 && seconds < 1e6)) {
            return call_misuse(call, "%g is no time limit", seconds);
        }
    }
    if (is_busy != nullptr && *is_busy) {
        return call_misuse(call, "another task %s this %s already", USES[use].verb, channel->noun);
    }
    ChannelJob *job = job_create(call, sizeof(*job), work);
    if (job != nullptr) {
        job->channel   = channel;
        job->timeout   = seconds;
        job->count     = count;
        job->job.clean = USES[use].clean;
        InterlockedIncrement(&channel->users);
        if (is_busy != nullptr) {
            *is_busy = true;
        }
        if (text.data != nullptr) {
            job->text = job_copy(&job->job, text);
        }
    }
    return job_start(call, job != nullptr ? &job->job : nullptr);
}

CallStatus channel_write(Call *call) {
    return channel_start(call, CHANNEL_WRITES, 2, write_work, call->arguments[1].text, 0);
}

CallStatus channel_read_line(Call *call) {
    return channel_start(call, CHANNEL_READS, 1, read_line_work, (Text){}, 0);
}

CallStatus channel_read(Call *call) {
    int64_t count = call->arguments[1].kind != VALUE_NONE ? call->arguments[1].integer : (int64_t)READ_MAX;
    if (count < 1 || count > (int64_t)READ_MAX) {
        return call_misuse(call, "the count must be from 1 to %zu", READ_MAX);
    }
    return channel_start(call, CHANNEL_READS, 2, read_work, (Text){}, (size_t)count);
}
