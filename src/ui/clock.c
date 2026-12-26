#include "ui/clock.h"

#include <dwmapi.h>
#include <stdatomic.h>
#include <stdlib.h>

struct Clock {
    HWND        target;
    UINT        message;
    HANDLE      thread, wanted, timer;
    atomic_bool is_over;
};

static int64_t now_ticks(void) {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return now.QuadPart;
}

static int64_t ticks_per_second(void) {
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    return frequency.QuadPart;
}

// Of one refresh
static int64_t period_ticks(void) {
    DWM_TIMING_INFO info   = { .cbSize = sizeof(info) };
    int64_t         second = ticks_per_second();
    int64_t period = SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &info)) ? (int64_t)info.qpcRefreshPeriod : 0;
    return period > second / 1000 && period < second / 10 ? period : second / 60;
}

double clock_rate(void) {
    return (double)ticks_per_second() / (double)period_ticks();
}

// DwmFlush returns at once when there is no screen, as in a locked session, and then nothing else would slow us down
static int64_t wait_for_refresh(const Clock *clock, int64_t last) {
    int64_t period = period_ticks();
    DwmFlush();
    int64_t left = last + period - now_ticks();
    if (left > period / 10 && left <= period) {
        LARGE_INTEGER due = { .QuadPart = -(left * 10'000'000 / ticks_per_second()) };
        if (SetWaitableTimer(clock->timer, &due, 0, nullptr, nullptr, FALSE)) {
            WaitForSingleObject(clock->timer, 100);
        }
    }
    return now_ticks();
}

static DWORD WINAPI run(void *user) {
    Clock  *clock = user;
    int64_t last  = 0;
    for (;;) {
        WaitForSingleObject(clock->wanted, INFINITE);
        if (clock->is_over) {
            return 0;
        }
        last = wait_for_refresh(clock, last);
        PostMessageW(clock->target, clock->message, 0, 0);
    }
}

Clock *clock_create(HWND target, UINT message) {
    Clock *clock = calloc(1, sizeof(*clock));
    if (clock == nullptr) {
        return nullptr;
    }
    clock->target  = target;
    clock->message = message;
    clock->wanted  = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    clock->timer   = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    clock->thread  = clock->wanted != nullptr && clock->timer != nullptr
                         ? CreateThread(nullptr, 64 << 10, run, clock, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr)
                         : nullptr;
    if (clock->thread == nullptr) {
        clock_destroy(clock);
        return nullptr;
    }
    return clock;
}

void clock_want(Clock *clock) {
    SetEvent(clock->wanted);
}

void clock_destroy(Clock *clock) {
    if (clock == nullptr) {
        return;
    }
    if (clock->thread != nullptr) {
        clock->is_over = true;
        SetEvent(clock->wanted);
        WaitForSingleObject(clock->thread, INFINITE); // One refresh at most
        CloseHandle(clock->thread);
    }
    if (clock->wanted != nullptr) {
        CloseHandle(clock->wanted);
    }
    if (clock->timer != nullptr) {
        CloseHandle(clock->timer);
    }
    free(clock);
}
