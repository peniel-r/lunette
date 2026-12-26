// The objects of an app. A handle stays safe to use after its object is gone: it gives nullptr.
// Only for the main thread.
#ifndef LUNETTE_HANDLE_H
#define LUNETTE_HANDLE_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t index, generation; // Generation 0 is never valid
} Handle;

typedef struct ObjectType {
    const char *name;              // As Lua sees it, such as "Buffer"
    void (*destroy)(void *object); // nullptr: Lua owns the object, so it is not in this table
    void (*drop)(void *object);    // When no script can reach it any more, such as a window. nullptr: destroy
} ObjectType;

typedef struct {
    struct HandleSlot *slots;
    uint32_t           capacity, count, free, newest; // The last two are indexes plus one
} Handles;

// The table owns the object from now on. When it fails, for want of memory, the caller still does
[[nodiscard]] bool handles_add(Handles *handles, const ObjectType *type, void *object, Handle *handle);
// The same for one that stands for an object elsewhere, and needs another `destroy` than its type
[[nodiscard]] bool handles_add_with(Handles *handles, const ObjectType *type, void *object, void (*destroy)(void *),
                                    Handle *handle);
// nullptr if the object is closed or of another type
void *handles_get(const Handles *handles, Handle handle, const ObjectType *type);
// False if it was closed already
bool handles_close(Handles *handles, Handle handle);
// The same when no script can reach it any more
bool handles_drop(Handles *handles, Handle handle);
// Newest first, because objects may need older ones. Then frees the table, which can be used again
void handles_close_all(Handles *handles);

#endif
