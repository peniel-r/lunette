// Starts this program once more, in an AppContainer: a process that can open almost nothing by itself. It can read what
// all apps of the store can, such as the libraries of Windows, and has a folder and a registry key of its own.
#ifndef LUNETTE_CONTAINER_H
#define LUNETTE_CONTAINER_H

#include "base/error.h"

#include <wchar.h>

typedef struct {
    const wchar_t        *name;       // Of the container: two with the same one share its folder. At most 64 characters
    const wchar_t        *title;      // For people
    const wchar_t *const *arguments;  // Ends with nullptr. The first one after the name of the program
    void                 *handles[2]; // It gets these, and the ones for input and output. nullptr: none
    bool                  has_microphone;
    bool                  is_open; // Only for tests with AddressSanitizer: without walls
} ContainerOptions;

typedef struct {
    void    *process, *job;
    uint32_t id;
} Container;

[[nodiscard]] bool container_start(Container *container, const ContainerOptions *options, Error *error);
// Ends it if it still runs. A zeroed one is fine
void container_close(Container *container);
// Deletes its folder and its key. True also if there is none
bool container_forget(const wchar_t *name);

#endif
