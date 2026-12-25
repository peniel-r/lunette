// The commands `lunette run` and `lunette check`. What goes wrong is written to standard error
#ifndef LUNETTE_RUN_H
#define LUNETTE_RUN_H

// Runs main.lua as a task, which gets the arguments, until no task is left. If that task fails, the app ends. False if
// it could not start or any task failed
[[nodiscard]] bool run_app(const char *folder, const char *const *arguments, int count);

// Compiles every file without running it. False also if a file uses a global variable that neither Lunette provides nor
// the file declares, except as _G.name
[[nodiscard]] bool run_check(const char *folder);

#endif
