#include "kernel/broker.h"

#include <stdlib.h>

constexpr int PENDING_MAX = 1'000; // Calls that wait at the same time. Each can have a thread

typedef struct Pending {
    struct Pending     *next;
    const WireFunction *function;
    Operation          *operation;
    uint32_t            id;
} Pending;

// Waits for the next message on another thread. It is started again after each one
typedef struct {
    Operation   operation;
    const Wire *wire;
    Message     message;
    char       *body;
    bool        ok;
} Receiving;

typedef struct {
    App             *app;
    const Wire      *wire;
    const WireTable *table;
    Pending         *pending;
    int              count;
    bool             is_gone;
} Broker;

static void send_answer(Broker *broker, uint32_t id, WireWriter *body) {
    broker->is_gone = !wire_send(broker->wire, (Message){ .kind = MESSAGE_ANSWER, .id = id }, body) || broker->is_gone;
    writer_free(body);
}

static void answer_error(Broker *broker, uint32_t id, CallStatus status, const Error *error) {
    WireWriter body = {};
    writer_number(&body, (uint64_t)status);
    writer_error(&body, error);
    broker->is_gone = broker->is_gone || body.failed; // Not even memory for this
    send_answer(broker, id, &body);
}

static void answer(Broker *broker, uint32_t id, const WireFunction *function, CallStatus status, const Call *call) {
    if (status != CALL_OK) {
        answer_error(broker, id, status, &call->error);
        return;
    }
    WireWriter body = {};
    writer_number(&body, CALL_OK);
    if (function->signature.result.kind != VALUE_NONE) {
        writer_value(&body, &call->result);
    }
    if (body.failed) {
        Error error = {};
        error_set(&error, "too_large", "answer", "the result has more than %zu MB", MESSAGE_MAX >> 20);
        writer_free(&body);
        answer_error(broker, id, CALL_FAILED, &error);
        return;
    }
    send_answer(broker, id, &body);
}

static CallStatus run(const Broker *broker, const WireFunction *function, WireReader *reader, Call *call) {
    const Signature *signature = &function->signature;
    if (!app_may(broker->app, function->function->capability)) {
        return call_misuse(call, "the app does not have the capability '%s'", function->function->capability);
    }
    for (int i = 0; i < signature->count; i++) {
        call->arguments[i] = reader_value(reader, &broker->app->call, &signature->parameters[i], &broker->app->handles);
    }
    return reader_end(reader) ? function->function->run(call) : call_misuse(call, "the arguments are damaged");
}

static void start_call(Broker *broker, const Message *message, const char *body) {
    if (message->function >= broker->table->count) {
        broker->is_gone = true; // Our own program never asks for this
        return;
    }
    const WireFunction *function = &broker->table->functions[message->function];
    WireReader          reader   = { .data = body, .left = message->size };
    Arena              *arena    = &broker->app->call;
    size_t              mark     = arena->used;
    Call                call     = { .app = broker->app };
    Pending            *pending  = nullptr;
    CallStatus          status;
    if (function->signature.waits &&
        (broker->count == PENDING_MAX || (pending = malloc(sizeof(*pending))) == nullptr)) {
        status = call_fail(&call, "busy", "wait", "the app waits for too much at the same time");
    } else {
        status = run(broker, function, &reader, &call);
    }
    if (status == CALL_WAITS && pending != nullptr) {
        *pending               = (Pending){ broker->pending, function, call.operation, message->id };
        call.operation->waiter = pending;
        broker->pending        = pending;
        broker->count++;
    } else {
        if (status == CALL_WAITS) {
            loop_release(broker->app->loop, call.operation);
            status = call_misuse(&call, "it waits, which its description does not say");
        }
        free(pending);
        answer(broker, message->id, function, status, &call);
    }
    arena_reset(arena, mark);
}

static void forget(Broker *broker, Pending *pending) {
    Pending **place = &broker->pending;
    while (*place != pending) {
        place = &(*place)->next;
    }
    *place = pending->next;
    broker->count--;
    free(pending);
}

static void end_call(Broker *broker, Operation *operation) {
    Pending   *pending = operation->waiter;
    Arena     *arena   = &broker->app->call;
    size_t     mark    = arena->used;
    Call       call    = { .app = broker->app, .operation = operation };
    CallStatus status  = operation->finish != nullptr ? operation->finish(operation, &call) : CALL_OK;
    answer(broker, pending->id, pending->function, status, &call);
    arena_reset(arena, mark);
    forget(broker, pending);
    loop_release(broker->app->loop, operation);
}

static void cancel_call(Broker *broker, uint32_t id) {
    Pending *pending = broker->pending;
    while (pending != nullptr && pending->id != id) {
        pending = pending->next;
    }
    if (pending != nullptr) { // Otherwise the answer is on its way already
        Error error = {};
        error_set(&error, "cancelled", "wait", "nobody waits for it");
        loop_release(broker->app->loop, pending->operation);
        forget(broker, pending);
        answer_error(broker, id, CALL_FAILED, &error);
    }
}

static void receive(Operation *operation) {
    Receiving *receiving = (Receiving *)operation;
    receiving->ok        = wire_receive(receiving->wire, &receiving->message, &receiving->body);
}

static void keep(Operation *) {} // It lies in broker_serve

void broker_serve(App *app, const Wire *wire, const WireTable *table) {
    Broker    broker    = { .app = app, .wire = wire, .table = table };
    Receiving receiving = { .operation = { .work = receive, .destroy = keep }, .wire = wire };
    broker.is_gone      = !loop_start(app->loop, &receiving.operation);
    while (!broker.is_gone) {
        Operation *operation = loop_next(app->loop, true);
        if (operation == nullptr) {
            continue; // Something else has happened, which is only for apps with windows
        }
        if (operation != &receiving.operation) {
            end_call(&broker, operation);
            continue;
        }
        if (!receiving.ok) {
            break;
        }
        const Message *message = &receiving.message;
        switch (message->kind) {
            case MESSAGE_CALL:
                start_call(&broker, message, receiving.body);
                break;
            case MESSAGE_CANCEL:
                cancel_call(&broker, message->id);
                break;
            case MESSAGE_CLOSE:
                handles_close(&app->handles, (Handle){ message->id, message->function });
                break;
            case MESSAGE_START:
            case MESSAGE_ANSWER:
            default:
                broker.is_gone = true;
                break;
        }
        free(receiving.body);
        receiving.body              = nullptr;
        receiving.operation.is_done = false;
        broker.is_gone              = broker.is_gone || !loop_start(app->loop, &receiving.operation);
    }
    free(receiving.body);
    while (broker.pending != nullptr) {
        loop_release(app->loop, broker.pending->operation);
        forget(&broker, broker.pending);
    }
}
