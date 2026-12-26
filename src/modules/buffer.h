#ifndef LUNETTE_BUFFER_H
#define LUNETTE_BUFFER_H

#include "kernel/handle.h"

#include <stddef.h>
#include <stdint.h>

extern const ObjectType BUFFER_TYPE;

// The memory of a buffer of u8, valid until the function of the module returns. False if it holds something else
bool buffer_bytes_of(const void *buffer, const uint8_t **bytes, size_t *size);

#endif
