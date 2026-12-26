// The commands `lunette run` and `lunette check`. What goes wrong is written to standard error
#ifndef LUNETTE_RUN_H
#define LUNETTE_RUN_H

#include <wchar.h>

// Runs main.lua as a task, which gets the arguments, until no task is left. If that task fails, the app ends. False if
// it could not start or any task failed
[[nodiscard]] bool run_app(const char *folder, const char *const *arguments, int count);

// The same in a container that keeps it from everything but what app.toml allows, see DESIGN.md
typedef struct {
    const char    *folder;
    const char    *data;      // The folder for its data
    const wchar_t *container; // Its name: apps with the same one are not kept from each other
    bool           is_open;   // Only for tests with AddressSanitizer: another process, but no container
} Isolation;

[[nodiscard]] bool run_isolated(const Isolation *isolation, const char *const *arguments, int count);
// In the container: `lunette isolated <in> <out>`, with the numbers of two pipes
[[nodiscard]] bool run_inside(const char *in, const char *out);

// Compiles every file without running it. False also if a file uses a global variable that neither Lunette provides nor
// the file declares, except as _G.name
[[nodiscard]] bool run_check(const char *folder);

#endif
