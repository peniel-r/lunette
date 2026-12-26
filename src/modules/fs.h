// Files for jobs of other modules, with the same limits as in `fs`
#ifndef LUNETTE_FS_H
#define LUNETTE_FS_H

#include "kernel/job.h"
#include "platform/path.h"

// The first member of a struct of the module
typedef struct {
    Job          job;
    PathBase     base;
    const Grant *read, *write;
    Text         path, to; // As the app wrote them
    size_t       length;   // Of what is in the block: the text to write, or what was read
} FsJob;

// Zeroed memory for a struct that starts with an FsJob. nullptr if there is none, which job_start understands
[[nodiscard]] void *fs_job_create(Call *call, size_t size, Text path, void (*work)(Job *));
// For `work`: the file becomes the block. False with the error of the job if the app may not read it, or if it has more
// than `most` bytes
bool fs_job_read(FsJob *job, size_t most);

#endif
