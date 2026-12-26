#include "kernel/remote.h"

#include <stdlib.h>
#include <windows.h>

typedef struct Answer {
    struct Answer *next;
    uint32_t       id;
    HANDLE         done;
    char          *body; // From malloc. nullptr: the broker is gone
    size_t         size;
} Answer;

struct Remote {
    const Wire      *wire;
    const WireTable *table;
    HANDLE           thread;
    SRWLOCK          sending;
    SRWLOCK          lock; // For what follows
    Answer          *answers;
    uint32_t         id;
    bool             is_gone;
};

// Stands for an object of the broker
typedef struct {
    App   *app;
    Handle handle;
} RemoteObject;

// ---- The thread that reads the answers

static void hand_over(Remote *remote, const Message *message, char *body) {
    AcquireSRWLockExclusive(&remote->lock);
    Answer **place = &remote->answers;
    while (*place != nullptr && (*place)->id != message->id) {
        place = &(*place)->next;
    }
    Answer *answer = *place;
    if (answer != nullptr) {
        *place       = answer->next;
        answer->body = body;
        answer->size = message->size;
        SetEvent(answer->done); // Within the lock: after it, the answer may be gone
    } else {
        free(body);
    }
    ReleaseSRWLockExclusive(&remote->lock);
}

static DWORD WINAPI read_answers(void *user) {
    Remote *remote = user;
    Message message;
    char   *body;
    while (wire_receive(remote->wire, &message, &body)) {
        hand_over(remote, &message, body);
    }
    AcquireSRWLockExclusive(&remote->lock);
    remote->is_gone = true;
    for (; remote->answers != nullptr; remote->answers = remote->answers->next) {
        SetEvent(remote->answers->done);
    }
    ReleaseSRWLockExclusive(&remote->lock);
    return 0;
}

Remote *remote_open(const Wire *wire, const WireTable *table) {
    Remote *remote = calloc(1, sizeof(*remote));
    if (remote == nullptr) {
        return nullptr;
    }
    *remote        = (Remote){ .wire = wire, .table = table, .sending = SRWLOCK_INIT, .lock = SRWLOCK_INIT };
    remote->thread = CreateThread(nullptr, 0, read_answers, remote, 0, nullptr);
    if (remote->thread == nullptr) {
        free(remote);
        return nullptr;
    }
    return remote;
}

void remote_close(Remote *remote) {
    if (remote == nullptr) {
        return;
    }
    do { // It may just be between two reads
        CancelSynchronousIo(remote->thread);
    } while (WaitForSingleObject(remote->thread, 5) == WAIT_TIMEOUT);
    CloseHandle(remote->thread);
    free(remote);
}

// ---- Asking

static bool send_message(Remote *remote, Message message, const WireWriter *body) {
    AcquireSRWLockExclusive(&remote->sending);
    bool ok = wire_send(remote->wire, message, body);
    ReleaseSRWLockExclusive(&remote->sending);
    return ok;
}

static void close_outside(Remote *remote, Handle handle) {
    // If this fails, the broker is gone, and its objects with it
    (void)send_message(remote, (Message){ .kind = MESSAGE_CLOSE, .id = handle.index, .function = handle.generation },
                       nullptr);
}

// On any thread. Once `stop` is set, the broker ends the call, and still answers. False if it is gone
static bool ask(Remote *remote, size_t function, const WireWriter *body, HANDLE stop, Answer *answer) {
    *answer = (Answer){ .done = CreateEventW(nullptr, TRUE, FALSE, nullptr) };
    if (answer->done == nullptr) {
        return false;
    }
    AcquireSRWLockExclusive(&remote->lock);
    bool ok = !remote->is_gone;
    if (ok) {
        answer->id      = ++remote->id;
        answer->next    = remote->answers;
        remote->answers = answer;
    }
    ReleaseSRWLockExclusive(&remote->lock);
    if (ok) {
        // If sending fails, the thread that reads ends as well, and sets the event
        Message message = { .kind = MESSAGE_CALL, .id = answer->id, .function = (uint32_t)function };
        ok              = send_message(remote, message, body);
        if (ok && stop != nullptr &&
            WaitForMultipleObjects(2, (HANDLE[]){ answer->done, stop }, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
            (void)send_message(remote, (Message){ .kind = MESSAGE_CANCEL, .id = answer->id }, nullptr);
        }
        WaitForSingleObject(answer->done, INFINITE);
    }
    CloseHandle(answer->done);
    return answer->body != nullptr;
}

// ---- Calls

static CallStatus fail_gone(Call *call) {
    return call_fail(call, "closed", "ask", "the process that works for this app is gone");
}

static void destroy_object(void *user) {
    RemoteObject *object = user;
    close_outside(object->app->outside, object->handle);
    app_free(object->app, object, sizeof(*object));
}

static CallStatus add_object(Call *call, const ObjectType *type, Handle outside) {
    RemoteObject *object = app_allocate(call->app, sizeof(*object));
    if (object == nullptr) {
        close_outside(call->app->outside, outside);
        return call_fail(call, "no_memory", "create", "no memory for another %s", type->name);
    }
    *object = (RemoteObject){ call->app, outside };
    if (!handles_add_with(&call->app->handles, type, object, destroy_object, &call->result.handle)) {
        destroy_object(object);
        return call_fail(call, "no_memory", "create", "no memory for another %s", type->name);
    }
    call->result.kind = VALUE_OBJECT;
    return CALL_OK;
}

// What it gives points into the answer and the arena
static CallStatus read_answer(Call *call, const Signature *signature, const char *body, size_t size, Arena *arena) {
    WireReader reader = { .data = body, .left = size };
    CallStatus status = (CallStatus)reader_number(&reader);
    call->result      = (Value){};
    if (status != CALL_OK) {
        reader_error(&reader, &call->error);
    } else if (signature->result.kind != VALUE_NONE) {
        call->result = reader_value(&reader, arena, &signature->result, nullptr);
    }
    if (!reader_end(&reader)) {
        return call_fail(call, "no_memory", "ask", "no memory for the result");
    }
    return status == CALL_OK && call->result.kind == VALUE_OBJECT
               ? add_object(call, signature->result.type, call->result.handle)
               : status;
}

typedef struct {
    Job                 job;
    const WireFunction *function;
    size_t              number;
    WireWriter          request;
    Answer              answer;
    bool                is_read;
} RemoteJob;

static void call_work_outside(Job *base) {
    RemoteJob *job = (RemoteJob *)base;
    if (!ask(base->app->outside, job->number, &job->request, base->stop, &job->answer)) {
        job_fail(base, "closed", "ask", "the process that works for this app is gone");
    }
    writer_free(&job->request);
}

static CallStatus call_finish(Job *base, Call *call) {
    RemoteJob *job = (RemoteJob *)base;
    job->is_read   = true;
    return read_answer(call, &job->function->signature, job->answer.body, job->answer.size, &base->arena);
}

static void call_clean(Job *base) {
    RemoteJob *job = (RemoteJob *)base;
    if (job->answer.body != nullptr && !job->is_read && job->function->signature.result.kind == VALUE_OBJECT) {
        // Nobody waited for the object any more
        WireReader reader = { .data = job->answer.body, .left = job->answer.size };
        CallStatus status = (CallStatus)reader_number(&reader);
        Value      result = status == CALL_OK
                                ? reader_value(&reader, &base->arena, &job->function->signature.result, nullptr)
                                : (Value){};
        if (result.kind == VALUE_OBJECT) {
            close_outside(base->app->outside, result.handle);
        }
    }
    free(job->answer.body);
    writer_free(&job->request);
}

bool remote_has(const Remote *remote, const Function *function) {
    return remote != nullptr && wire_find(remote->table, function) < remote->table->count;
}

CallStatus remote_call(Call *call, const Function *function) {
    Remote             *remote  = call->app->outside;
    size_t              number  = wire_find(remote->table, function);
    const WireFunction *outside = &remote->table->functions[number];
    WireWriter          request = {};
    for (int i = 0; i < outside->signature.count; i++) {
        Value value = call->arguments[i];
        if (value.kind == VALUE_OBJECT) {
            value.handle = ((const RemoteObject *)call->arguments[i].object)->handle;
        }
        writer_value(&request, &value);
    }
    if (request.failed) {
        writer_free(&request);
        return call_fail(call, "too_large", "ask", "the arguments have more than %zu MB, or there is no memory",
                         MESSAGE_MAX >> 20);
    }
    if (outside->signature.waits) {
        RemoteJob *job = job_create(call, sizeof(*job), call_work_outside);
        if (job == nullptr) {
            writer_free(&request);
            return job_start(call, nullptr);
        }
        job->function   = outside;
        job->number     = number;
        job->request    = request;
        job->job.finish = call_finish;
        job->job.clean  = call_clean;
        return job_start(call, &job->job);
    }
    Answer answer;
    bool   ok = ask(remote, number, &request, nullptr, &answer);
    writer_free(&request);
    if (!ok) {
        return fail_gone(call);
    }
    char *body = arena_push(&call->app->call, answer.size + 1, 1); // Until Lua has the result
    if (body != nullptr) {
        memcpy(body, answer.body, answer.size);
    }
    free(answer.body);
    return body != nullptr ? read_answer(call, &outside->signature, body, answer.size, &call->app->call)
                           : call_fail(call, "no_memory", "ask", "no memory for the result");
}

bool remote_fetch(Job *job, const Function *function, Text argument, size_t *length) {
    Remote    *remote  = job->app->outside;
    size_t     number  = wire_find(remote->table, function);
    WireWriter request = {};
    Answer     answer  = {};
    writer_value(&request, &(Value){ .kind = VALUE_TEXT, .text = argument });
    bool ok = !request.failed && ask(remote, number, &request, job->stop, &answer);
    writer_free(&request);
    if (!ok) {
        return job_fail(job, "closed", "ask", "the process that works for this app is gone");
    }
    Call  call  = {};
    Error error = {};
    ok = read_answer(&call, &remote->table->functions[number].signature, answer.body, answer.size, &job->arena) ==
         CALL_OK;
    if (ok) {
        *length = call.result.text.length;
        ok      = job_grow(job, *length);
        if (ok) {
            memcpy(job->block, call.result.text.data, *length);
        }
    } else {
        // The texts of the error lie in the answer
        error     = call.error;
        Text code = job_copy(job, text_of(error.code)), op = job_copy(job, text_of(error.op));
        job_fail(job, code.data != nullptr ? code.data : "failed", op.data != nullptr ? op.data : "ask", "%s",
                 error.message);
        job->error.os = error.os;
    }
    free(answer.body);
    return ok;
}
