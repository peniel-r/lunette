#include "platform/meter.h"

// Before windows.h, which brings an older one otherwise
#include <winsock2.h>
#include <ws2ipdef.h>

#include <iphlpapi.h>
#include <netioapi.h>
#include <windows.h>
#include <winioctl.h>
#include <winternl.h>

constexpr double SECONDS_LEAST = 0.1;

static int64_t ticks_per_second(void) {
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    return frequency.QuadPart;
}

static void count_cores(Counters *counters) {
    SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION cores[CORES_MAX];
    ULONG                                    size = 0;
    if (NtQuerySystemInformation(SystemProcessorPerformanceInformation, cores, sizeof(cores), &size) < 0) {
        return;
    }
    counters->core_count = (int)(size / sizeof(cores[0]));
    for (int i = 0; i < counters->core_count; i++) {
        counters->idle[i]  = (uint64_t)cores[i].IdleTime.QuadPart;
        counters->total[i] = (uint64_t)(cores[i].KernelTime.QuadPart + cores[i].UserTime.QuadPart); // Idle is in Kernel
    }
}

// Of each drive that is built in. A container may not ask the disks themselves
static void count_disks(Counters *counters) {
    DWORD drives = GetLogicalDrives();
    for (wchar_t letter = L'A'; letter <= L'Z'; letter++) {
        wchar_t root[] = { letter, L':', L'\\', 0 }, path[] = { L'\\', L'\\', L'.', L'\\', letter, L':', 0 };
        if ((drives >> (letter - L'A') & 1) == 0 || GetDriveTypeW(root) != DRIVE_FIXED) {
            continue;
        }
        DISK_PERFORMANCE disk = {};
        DWORD            size;
        HANDLE drive = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (drive != INVALID_HANDLE_VALUE) {
            if (DeviceIoControl(drive, IOCTL_DISK_PERFORMANCE, nullptr, 0, &disk, sizeof(disk), &size, nullptr)) {
                counters->disk_read += (uint64_t)disk.BytesRead.QuadPart;
                counters->disk_written += (uint64_t)disk.BytesWritten.QuadPart;
            }
            CloseHandle(drive);
        }
    }
}

// Only what is hardware: filters and tunnels count the same bytes again
static void count_network(Counters *counters) {
    MIB_IF_TABLE2 *table = nullptr;
    if (GetIfTable2(&table) != NO_ERROR) {
        return;
    }
    for (ULONG i = 0; i < table->NumEntries; i++) {
        const MIB_IF_ROW2 *row = &table->Table[i];
        if (row->InterfaceAndOperStatusFlags.HardwareInterface && !row->InterfaceAndOperStatusFlags.FilterInterface) {
            counters->received += row->InOctets;
            counters->sent += row->OutOctets;
        }
    }
    FreeMibTable(table);
}

static Counters count(void) {
    Counters      counters = {};
    LARGE_INTEGER time;
    count_cores(&counters);
    count_disks(&counters);
    count_network(&counters);
    QueryPerformanceCounter(&time);
    counters.time = time.QuadPart;
    return counters;
}

// 0 if it has become less, as after a drive or a network adapter has gone
static double grown(uint64_t before, uint64_t now) {
    return now > before ? (double)(now - before) : 0;
}

void meter_start(Meter *meter) {
    *meter                    = (Meter){ .last = count() };
    meter->reading.core_count = meter->last.core_count;
}

const Reading *meter_read(Meter *meter) {
    Reading        *reading = &meter->reading;
    const Counters *last    = &meter->last;
    LARGE_INTEGER   time;
    MEMORYSTATUSEX  memory = { .dwLength = sizeof(memory) };
    if (GlobalMemoryStatusEx(&memory)) {
        reading->memory       = memory.ullTotalPhys - memory.ullAvailPhys;
        reading->memory_total = memory.ullTotalPhys;
    }
    QueryPerformanceCounter(&time);
    if ((double)(time.QuadPart - last->time) < SECONDS_LEAST * (double)ticks_per_second()) {
        return reading;
    }
    Counters now     = count();
    double   seconds = (double)(now.time - last->time) / (double)ticks_per_second(), sum = 0;
    reading->core_count = now.core_count;
    for (int i = 0; i < now.core_count; i++) {
        double total = grown(last->total[i], now.total[i]), idle = grown(last->idle[i], now.idle[i]);
        double busy       = total > 0 ? 1 - idle / total : 0;
        reading->cores[i] = busy > 0 ? busy : 0; // Windows counts both one after the other
        sum += reading->cores[i];
    }
    reading->cpu          = now.core_count > 0 ? sum / now.core_count : 0;
    reading->disk_read    = grown(last->disk_read, now.disk_read) / seconds;
    reading->disk_written = grown(last->disk_written, now.disk_written) / seconds;
    reading->received     = grown(last->received, now.received) / seconds;
    reading->sent         = grown(last->sent, now.sent) / seconds;
    meter->last           = now;
    return reading;
}
