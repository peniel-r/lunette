// Cuts a polygon into triangles
#ifndef LUNETTE_POLYGON_H
#define LUNETTE_POLYGON_H

#include <stddef.h>
#include <stdint.h>

constexpr uint32_t POLYGON_MAX = 1000; // Points. The time for the worst ones grows with the third power

// `links` has room for twice as many numbers as there are points, `indices` for three times as many. Returns how many
// indices there are. One that crosses itself gives some triangles
size_t polygon_triangles(const float (*points)[2], uint32_t count, uint32_t *links, uint32_t *indices);

#endif
