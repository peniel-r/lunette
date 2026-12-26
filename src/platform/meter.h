// How busy the PC is: processors, memory, disks and network. Works in an AppContainer as well.
#ifndef LUNETTE_METER_H
#define LUNETTE_METER_H

#include <stdint.h>

constexpr int CORES_MAX = 64; // Of one group of processors, which is all that Windows tells about at once

typedef struct {
    int      core_count;
    double   cores[CORES_MAX]; // 0 to 1
    double   cpu;              // Of all of them
    uint64_t memory, memory_total;
    double   disk_read, disk_written, received, sent; // Bytes per second
} Reading;

// All numbers since Windows has started
typedef struct {
    int64_t  time;
    int      core_count;
    uint64_t idle[CORES_MAX], total[CORES_MAX];
    uint64_t disk_read, disk_written, received, sent;
} Counters;

typedef struct {
    Counters last;
    Reading  reading;
} Meter;

void meter_start(Meter *meter);
// Since the last time. Too soon after that, it is the same reading again, because the times of processors only change
// 64 times a second
const Reading *meter_read(Meter *meter);

#endif
