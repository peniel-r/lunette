// Samples between two threads, of which one only writes and one only reads. Neither waits for the other
#ifndef LUNETTE_RING_H
#define LUNETTE_RING_H

#include <stdatomic.h>
#include <stddef.h>
#include <string.h>

typedef struct {
    float         *data;
    size_t         size;          // In floats
    _Atomic size_t written, read; // They only grow
} Ring;

static inline size_t ring_filled(const Ring *ring) {
    return atomic_load_explicit(&ring->written, memory_order_acquire) -
           atomic_load_explicit(&ring->read, memory_order_acquire);
}

static inline size_t ring_room(const Ring *ring) {
    return ring->size - ring_filled(ring);
}

// Only for the thread that writes. `count` must fit
static inline void ring_write(Ring *ring, const float *data, size_t count) {
    size_t written = atomic_load_explicit(&ring->written, memory_order_relaxed), place = written % ring->size;
    size_t first = count < ring->size - place ? count : ring->size - place;
    memcpy(ring->data + place, data, first * sizeof(float));
    memcpy(ring->data, data + first, (count - first) * sizeof(float));
    atomic_store_explicit(&ring->written, written + count, memory_order_release);
}

// Only for the thread that reads. `index` counts from what is next and must be filled
static inline float ring_peek(const Ring *ring, size_t index) {
    return ring->data[(atomic_load_explicit(&ring->read, memory_order_relaxed) + index) % ring->size];
}

static inline void ring_drop(Ring *ring, size_t count) {
    atomic_fetch_add_explicit(&ring->read, count, memory_order_release);
}

static inline void ring_read(Ring *ring, float *data, size_t count) {
    size_t place = atomic_load_explicit(&ring->read, memory_order_relaxed) % ring->size;
    size_t first = count < ring->size - place ? count : ring->size - place;
    memcpy(data, ring->data + place, first * sizeof(float));
    memcpy(data + first, ring->data, (count - first) * sizeof(float));
    ring_drop(ring, count);
}

#endif
