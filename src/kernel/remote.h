// The side of an isolated app that may do nothing: it asks the broker. For scripts, the functions are the same.
#ifndef LUNETTE_REMOTE_H
#define LUNETTE_REMOTE_H

#include "kernel/job.h"
#include "kernel/wire.h"

typedef struct Remote Remote;

// nullptr if something is missing. Both must stay until it is closed
Remote *remote_open(const Wire *wire, const WireTable *table);
// After the app is closed. Then no job runs any more
void remote_close(Remote *remote);

bool remote_has(const Remote *remote, const Function *function); // Also for nullptr
// Instead of function->run, with the same arguments and results
CallStatus remote_call(Call *call, const Function *function);
// For `work` of a job, on its thread: a function that takes one text and gives a text, which becomes the block
bool remote_fetch(Job *job, const Function *function, Text argument, size_t *length);

#endif
