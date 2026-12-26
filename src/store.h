// Apps of others, for each user in `%LOCALAPPDATA%\\Lunette Apps\\<name>`: `app` is a copy of the folder, `pin` the
// SHA-256 of its files, and `data` its own files. They always run isolated. Errors go to standard error
#ifndef LUNETTE_STORE_H
#define LUNETTE_STORE_H

// Says what the app may do, and asks, unless the user has agreed on the command line. An app with the same name is
// replaced, and its data stays
[[nodiscard]] bool store_install(const char *folder, bool is_agreed);
[[nodiscard]] bool store_start(const char *name, const char *const *arguments, int count);
[[nodiscard]] bool store_list(void);
// With its data
[[nodiscard]] bool store_uninstall(const char *name, bool is_agreed);
// Isolated, but from its folder and without installing it. Its data has a place of its own
[[nodiscard]] bool store_try(const char *folder, const char *const *arguments, int count);

#endif
