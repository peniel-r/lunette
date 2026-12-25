#include "modules/modules.h"

#include <windows.h>

static CallStatus time_sleep(Call *call) {
    double seconds = call->arguments[0].number;
    if (!loop_is_duration(seconds)) {
        return call_misuse(call, "%g is no duration", seconds);
    }
    return call_wait(call, loop_sleep(call->app->loop, seconds));
}

static CallStatus time_now(Call *call) {
    LARGE_INTEGER frequency, count;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&count);
    call->result = (Value){ .kind = VALUE_NUMBER, .number = (double)count.QuadPart / (double)frequency.QuadPart };
    return CALL_OK;
}

static CallStatus time_unix(Call *call) {
    constexpr uint64_t FROM_1601_TO_1970 = 116'444'736'000'000'000;
    FILETIME           time;
    GetSystemTimePreciseAsFileTime(&time);
    uint64_t ticks = (uint64_t)time.dwHighDateTime << 32 | time.dwLowDateTime;
    call->result   = (Value){ .kind = VALUE_NUMBER, .number = (double)(ticks - FROM_1601_TO_1970) / 1e7 };
    return CALL_OK;
}

static const Function FUNCTIONS[] = {
    { "sleep", time_sleep, "seconds: number", "later", nullptr, "Waits at least this long. Windows adds up to 16 ms." },
    { "now", time_now, "", "number", nullptr,
      "Seconds since some moment in the past. Never goes back, so it is right for measuring." },
    { "unix", time_unix, "", "number", nullptr, "Seconds since 1970, by the clock of the PC, which can be changed." },
};

const Module TIME_MODULE = {
    .name           = "time",
    .help           = "Waiting and measuring.",
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
