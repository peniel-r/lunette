// Clay with double precision, for src/ui/arrange.c. Clay itself is unchanged.
//
// It hands out what is left in a row bit by bit until less than 0.01 is left. In single precision, the bits can be too
// small to change a width, and then that never ends. In double precision they always change it, up to the sizes that
// arrange.c lets through.
#include <emmintrin.h> // Before `float` becomes something else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define float double
#define CLAY_IMPLEMENTATION
#include <clay.h>
#undef float
