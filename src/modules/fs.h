// Files for jobs of other modules, with the same limits as in `fs`
#ifndef LUNETTE_FS_H
#define LUNETTE_FS_H

#include "kernel/job.h"
#include "platform/path.h"

// What the user has picked in a dialog. Until the app ends, it may be read and written without a capability
typedef struct Choice {
    struct Choice *next;
    const wchar_t *full;  // As the dialog gave it
    const wchar_t *place; // Its folder without links, and its name
    const wchar_t *real;  // Without any links
    bool           is_folder;
} Choice;

// The first member of a struct of the module
typedef struct {
    Job           job;
    PathBase      base;
    const Grant  *read, *write;
    const Choice *choices;  // Never change once they are in the list, so other threads can read them
    Text          path, to; // As the app wrote them
    size_t        length;   // Of what is in the block: the text to write, or what was read
} FsJob;

// Zeroed memory for a struct that starts with an FsJob. nullptr if there is none, which job_start understands
[[nodiscard]] void *fs_job_create(Call *call, size_t size, Text path, void (*work)(Job *));
// For `work`: the file becomes the block. False with the error of the job if the app may not read it, or if it has more
// than `most` bytes
bool fs_job_read(FsJob *job, size_t most);

// For `work` of a dialog: notes where the path leads now. nullptr with the error of the job
Choice *fs_choose(Job *job, Text path, bool is_folder);
// Then on the main thread. nullptr is fine. False if there is no memory
[[nodiscard]] bool fs_keep_choice(App *app, const Choice *choice);

#endif
