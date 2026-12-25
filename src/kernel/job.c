#include "kernel/job.h"
#include "base/wide.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>

constexpr size_t ARENA_RESERVE = 64 << 20; // Of address space, which costs nothing

static void work(Operation *operation) {
    Job *job = (Job *)operation;
    job->work(job);
}

static CallStatus finish(Operation *operation, Call *call) {
    Job *job = (Job *)operation;
    if (job->error.code != nullptr) {
        call->error = job->error;
        return CALL_FAILED;
    }
    if (job->finish != nullptr) {
        return job->finish(job, call);
    }
    call->result = job->result;
    return CALL_OK;
}

static void cancel(Operation *operation) {
    SetEvent(((Job *)operation)->stop);
}

static void destroy(Operation *operation) {
    Job *job = (Job *)operation;
    if (job->clean != nullptr) {
        job->clean(job);
    }
    app_uncount(job->app, job->block_size);
    free(job->block);
    CloseHandle(job->stop);
    Arena arena = job->arena; // The job lies in it
    arena_destroy(&arena);
}

void *job_create(Call *call, size_t size, void (*run)(Job *)) {
    Arena  arena;
    Job   *job  = arena_create(&arena, ARENA_RESERVE) ? arena_push(&arena, size, alignof(max_align_t)) : nullptr;
    HANDLE stop = job != nullptr ? CreateEventW(nullptr, TRUE, FALSE, nullptr) : nullptr;
    if (stop == nullptr) {
        arena_destroy(&arena);
        return nullptr;
    }
    *job = (Job){ .operation = { .work = work, .finish = finish, .cancel = cancel, .destroy = destroy },
                  .app       = call->app,
                  .arena     = arena,
                  .stop      = stop,
                  .work      = run };
    return job;
}

CallStatus job_start(Call *call, Job *job) {
    if (job != nullptr && job->error.code != nullptr) {
        call->error = job->error;
        destroy(&job->operation);
        return CALL_FAILED;
    }
    return call_work(call, job != nullptr ? &job->operation : nullptr);
}

void *job_push(Job *job, size_t size, size_t align) {
    void *memory = arena_push(&job->arena, size, align);
    if (memory == nullptr) {
        job_fail(job, "no_memory", "allocate", "no memory for this");
    }
    return memory;
}

Text job_copy(Job *job, Text text) {
    char *data = job_push(job, text.length + 1, 1);
    if (data != nullptr && text.length > 0) {
        memcpy(data, text.data, text.length);
    }
    return (Text){ data, data != nullptr ? text.length : 0 };
}

wchar_t *job_wide(Job *job, Text text) {
    Error    error = {};
    wchar_t *wide  = wide_from(&job->arena, text, &error);
    if (wide == nullptr && job->error.code == nullptr) {
        job->error = error;
    }
    return wide;
}

Text job_text(Job *job, const wchar_t *text, size_t length) {
    Text result = wide_to_text(&job->arena, text, length);
    if (result.data == nullptr) {
        job_fail(job, "no_memory", "allocate", "no memory for a text");
    }
    return result;
}

Value *job_values(Job *job, size_t count) {
    return count <= SIZE_MAX / sizeof(Value) ? job_push(job, count * sizeof(Value), alignof(Value)) : nullptr;
}

bool job_grow(Job *job, size_t size) {
    size_t more = size + 1 > job->block_size ? size + 1 - job->block_size : 0;
    if (more == 0) {
        return true;
    }
    if (!app_count(job->app, more)) {
        return job_fail(job, "no_memory", "allocate", "no memory for %zu KB", size / 1024);
    }
    char *block = realloc(job->block, size + 1);
    if (block == nullptr) {
        app_uncount(job->app, more);
        return job_fail(job, "no_memory", "allocate", "no memory for %zu KB", size / 1024);
    }
    job->block = block;
    job->block_size += more;
    return true;
}

Value job_take_block(Job *job, size_t length) {
    if (job->block == nullptr) {
        return value_text((Text){ "", 0 });
    }
    job->block[length] = 0;
    return (Value){ .kind = VALUE_BLOCK, .block = { &job->block, length } };
}

bool job_fail(Job *job, const char *code, const char *op, const char *format, ...) {
    if (job->error.code == nullptr) {
        va_list arguments;
        va_start(arguments, format);
        job->error = (Error){ .code = code, .op = op };
        vsnprintf(job->error.message, sizeof(job->error.message), format, arguments);
        va_end(arguments);
    }
    return false;
}

bool job_fail_os(Job *job, const char *op, uint32_t os) {
    if (job->error.code == nullptr) {
        error_set_os(&job->error, op, os);
    }
    return false;
}

bool job_is_stopped(const Job *job) {
    return WaitForSingleObject(job->stop, 0) == WAIT_OBJECT_0;
}
