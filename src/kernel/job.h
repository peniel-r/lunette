// Work on another thread that owns its memory. Whatever it copies from the arguments and whatever it finds out lies in
// its arena, which is freed all at once. The first thing that goes wrong is kept, so steps need not be checked one by
// one: a job that failed does not start, and `work` can return early.
#ifndef LUNETTE_JOB_H
#define LUNETTE_JOB_H

#include "kernel/module.h"

#include <wchar.h>

// The first member of a struct of the module
typedef struct Job {
    Operation operation;
    App      *app;
    Arena     arena;
    Error     error;                            // code: nullptr as long as all is well
    void     *stop;                             // An event of Windows, set when nobody waits for the job any more
    void (*work)(struct Job *job);              // On another thread
    CallStatus (*finish)(struct Job *, Call *); // Then on the main thread. nullptr: the result is `result`
    void (*clean)(struct Job *);                // At the end, for what is not memory. nullptr: nothing
    Value  result;                              // Its memory lies in the arena, or is the block
    char  *block;                               // For text that Lua takes over without a copy
    size_t block_size;
} Job;

// Zeroed memory for a struct that starts with a Job. nullptr if there is none, which job_start understands
[[nodiscard]] void *job_create(Call *call, size_t size, void (*work)(Job *));
// The script waits until it has ended. If the job failed already, it is destroyed, and the call fails
CallStatus job_start(Call *call, Job *job);

// ---- For setting it up, and for `work`. Without memory these set `error`

void    *job_push(Job *job, size_t size, size_t align); // Zeroed, or nullptr
Text     job_copy(Job *job, Text text);                 // With a zero after it
wchar_t *job_wide(Job *job, Text text);                 // For Windows. An error also if it is not UTF-8
Text     job_text(Job *job, const wchar_t *text, size_t length);
Value   *job_values(Job *job, size_t count);
// Makes the block this large, with room for a zero after it. Counts towards the memory of the app
[[nodiscard]] bool job_grow(Job *job, size_t size);
// `length` bytes of the block become the result, or a part of it
Value job_take_block(Job *job, size_t length);
// All return false
[[gnu::format(printf, 4, 5)]] bool job_fail(Job *job, const char *code, const char *op, const char *format, ...);
bool                               job_fail_os(Job *job, const char *op, uint32_t os);
bool                               job_is_stopped(const Job *job);

#endif
