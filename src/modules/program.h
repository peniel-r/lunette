// Runs another program and reads what it writes. For the module `process`
#ifndef LUNETTE_PROGRAM_H
#define LUNETTE_PROGRAM_H

#include "kernel/job.h"

typedef struct {
    const wchar_t *program; // Its full path, because Windows would search in more places than one expects
    wchar_t       *command; // From program_command
    const wchar_t *folder;  // Where it runs. nullptr: where we do
    Text           input;   // For its standard input
    double         timeout; // In seconds. 0: none
    size_t         output_max, errors_max;
} ProgramRequest;

typedef struct {
    uint32_t code;
    size_t   output; // The length of what is in the block of the job
    Text     errors; // The beginning of what it wrote to standard error
} ProgramResult;

// The command line for these arguments, each in quotes if it needs them. nullptr, with the error of the job, if they
// are too long or not text
wchar_t *program_command(Job *job, Text program, const Value *arguments, size_t count);
// Waits for its end. If the job is stopped or fails, the program is ended with all that it has started
[[nodiscard]] bool program_run(Job *job, const ProgramRequest *request, ProgramResult *result);

#endif
