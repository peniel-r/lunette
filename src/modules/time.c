#include "base/wide.h"
#include "modules/modules.h"

#include <windows.h>

constexpr uint64_t FROM_1601_TO_1970 = 116'444'736'000'000'000; // In units of 100 ns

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
    FILETIME time;
    GetSystemTimePreciseAsFileTime(&time);
    uint64_t ticks = (uint64_t)time.dwHighDateTime << 32 | time.dwLowDateTime;
    call->result   = (Value){ .kind = VALUE_NUMBER, .number = (double)(ticks - FROM_1601_TO_1970) / 1e7 };
    return CALL_OK;
}

// Counts from Monday, as ISO 8601. Windows counts from Sunday
static int weekday_of(const SYSTEMTIME *time) {
    return time->wDayOfWeek == 0 ? 7 : time->wDayOfWeek;
}

static CallStatus time_date(Call *call) {
    constexpr double LAST  = 253'402'300'799; // The end of the year 9999
    const Value     *given = &call->arguments[0];
    constexpr int    COUNT = 11, ROOM = 128;
    SYSTEMTIME       utc, time;
    wchar_t          texts[4][ROOM] = {};
    Value           *fields         = arena_push(&call->app->call, COUNT * sizeof(Value), alignof(Value));
    if (given->kind == VALUE_NONE) {
        GetSystemTime(&utc);
    } else {
        if (!(given->number >= 0 && given->number <= LAST)) {
            return call_misuse(call, "%g is no time from 1970 to 9999", given->number);
        }
        uint64_t ticks = (uint64_t)(given->number * 1e7) + FROM_1601_TO_1970;
        FileTimeToSystemTime(&(FILETIME){ .dwLowDateTime = (DWORD)ticks, .dwHighDateTime = (DWORD)(ticks >> 32) },
                             &utc);
    }
    if (!SystemTimeToTzSpecificLocalTime(nullptr, &utc, &time)) {
        time = utc; // Within hours of the end of 9999
    }
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &time, L"MMMM", texts[0], ROOM, nullptr);
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &time, L"dddd", texts[1], ROOM, nullptr);
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_LONGDATE, &time, nullptr, texts[2], ROOM, nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &time, nullptr, texts[3], ROOM);
    int numbers[] = { time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond, weekday_of(&time) };
    for (int i = 0; i < COUNT && fields != nullptr; i++) {
        if (i < 7) {
            fields[i] = value_integer(numbers[i]);
            continue;
        }
        Text text = wide_to_text(&call->app->call, texts[i - 7], wcslen(texts[i - 7]));
        fields[i] = value_text(text);
        fields    = text.data != nullptr ? fields : nullptr;
    }
    if (fields == nullptr) {
        return call_misuse(call, "no memory for the date");
    }
    call->result = value_list(VALUE_RECORD, fields, COUNT);
    return CALL_OK;
}

static const RecordType RECORDS[] = {
    { "Date",
      "year: integer, month: integer, day: integer, hour: integer, minute: integer, second: integer, weekday: integer, "
      "month_name: string, weekday_name: string, long_date: string, short_time: string",
      "`weekday` is 1 for Monday and 7 for Sunday. The texts are in the language of the user, and as Windows is set to "
      "write them: `short_time` is such as `17:05` or `5:05 PM`." },
    {},
};
static const Function FUNCTIONS[] = {
    { "sleep", time_sleep, "seconds: number", "later", nullptr, "Waits at least this long. Windows adds up to 16 ms." },
    { "now", time_now, "", "number", nullptr,
      "Seconds since some moment in the past. Never goes back, so it is right for measuring." },
    { "unix", time_unix, "", "number", nullptr, "Seconds since 1970, by the clock of the PC, which can be changed." },
    { "date", time_date, "seconds?: number", "Date", nullptr,
      "The date and time where the user is, now or at a time as `unix` gives it." },
};

const Module TIME_MODULE = {
    .name           = "time",
    .help           = "Waiting and measuring.",
    .records        = RECORDS,
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
