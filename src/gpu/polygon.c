#include "gpu/polygon.h"

// Twice the area of a triangle. Its sign is the direction
static double turn(const float *a, const float *b, const float *c) {
    return (double)(b[0] - a[0]) * (double)(c[1] - a[1]) - (double)(b[1] - a[1]) * (double)(c[0] - a[0]);
}

static bool is_at(const float *a, const float *b) {
    return a[0] == b[0] && a[1] == b[1];
}

typedef struct {
    const float (*points)[2];
    uint32_t *next, *previous; // The corners that are left
    double    sign;
} Outline;

// Whether the triangle at this corner can be cut off: no other corner is in it
static bool is_ear(const Outline *outline, uint32_t corner) {
    uint32_t     before = outline->previous[corner], after = outline->next[corner];
    const float *a = outline->points[before], *b = outline->points[corner], *c = outline->points[after];
    double       sign = outline->sign;
    if (turn(a, b, c) * sign < 0) {
        return false;
    }
    for (uint32_t i = outline->next[after]; i != before; i = outline->next[i]) {
        const float *p = outline->points[i];
        if (turn(a, b, p) * sign >= 0 && turn(b, c, p) * sign >= 0 && turn(c, a, p) * sign >= 0 && !is_at(p, a) &&
            !is_at(p, b) && !is_at(p, c)) {
            return false;
        }
    }
    return true;
}

size_t polygon_triangles(const float (*points)[2], uint32_t count, uint32_t *links, uint32_t *indices) {
    if (count < 3) {
        return 0;
    }
    Outline outline = { .points = points, .next = links, .previous = links + count };
    double  area    = 0;
    for (uint32_t i = 0; i < count; i++) {
        outline.next[i]     = i + 1 < count ? i + 1 : 0;
        outline.previous[i] = i > 0 ? i - 1 : count - 1;
        area += turn(points[0], points[i], points[outline.next[i]]);
    }
    outline.sign    = area < 0 ? -1 : 1;
    size_t   used   = 0;
    uint32_t corner = 0, misses = 0;
    bool     is_broken = false; // It crosses itself, so any corner will do
    for (uint32_t left = count; left > 2;) {
        uint32_t before = outline.previous[corner], after = outline.next[corner];
        if (!is_broken && !is_ear(&outline, corner)) {
            is_broken = ++misses > left;
            corner    = after;
            continue;
        }
        if (turn(points[before], points[corner], points[after]) != 0) {
            indices[used++] = before;
            indices[used++] = corner;
            indices[used++] = after;
        }
        outline.next[before]    = after;
        outline.previous[after] = before;
        corner                  = outline.next[after]; // Not always the same corner, which would make thin triangles
        misses                  = 0;
        left--;
    }
    return used;
}
