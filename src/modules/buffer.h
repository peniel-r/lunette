#ifndef LUNETTE_BUFFER_H
#define LUNETTE_BUFFER_H

#include "kernel/app.h"

#include <stddef.h>
#include <stdint.h>

typedef enum { ELEMENT_U8, ELEMENT_I16, ELEMENT_I32, ELEMENT_F32, ELEMENT_F64 } ElementKind;

typedef struct {
    ElementKind kind;
    size_t      count, size; // In elements, and in bytes
    void       *data;
} BufferView;

extern const ObjectType BUFFER_TYPE;

// Its memory, valid until the function of the module returns
BufferView buffer_view(const void *buffer);
// All 0. nullptr if there is no memory
[[nodiscard]] void *buffer_create(App *app, ElementKind kind, size_t count);

#endif
