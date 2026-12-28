#include "base/wide.h"
#include "modules/modules.h"
#include "platform/meter.h"

#include <windows.h>

constexpr size_t MONITORS_MAX = 32;
constexpr int    FIELD_COUNT  = 11;

typedef struct {
    Call  *call;
    Value *items;
    size_t count;
    bool   ok;
} Listing;

// Known only to newer versions of Windows, so it is looked up there. 96 is a scale of 1
static UINT dpi_of(HMONITOR monitor) {
    typedef HRESULT(WINAPI * GetDpi)(HMONITOR, int, UINT *, UINT *);
    HMODULE library = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    GetDpi  get     = library != nullptr ? (GetDpi)(void *)GetProcAddress(library, "GetDpiForMonitor") : nullptr;
    UINT    x = 96, y = 96;
    if (get != nullptr) {
        get(monitor, 0, &x, &y);
    }
    if (library != nullptr) {
        FreeLibrary(library);
    }
    return x;
}

static BOOL CALLBACK add_monitor(HMONITOR monitor, HDC, RECT *, LPARAM user) {
    Listing       *listing = (Listing *)user;
    Arena         *arena   = &listing->call->app->call;
    Value         *fields  = arena_push(arena, FIELD_COUNT * sizeof(Value), alignof(Value));
    MONITORINFOEXW info    = { .cbSize = sizeof(info) };
    if (listing->count == MONITORS_MAX || !GetMonitorInfoW(monitor, (MONITORINFO *)&info)) {
        return TRUE;
    }
    Text name   = wide_to_text(arena, info.szDevice, wcslen(info.szDevice));
    listing->ok = fields != nullptr && name.data != nullptr;
    if (!listing->ok) {
        return FALSE;
    }
    fields[0]                        = value_text(name);
    fields[1]                        = value_boolean((info.dwFlags & MONITORINFOF_PRIMARY) != 0);
    fields[2]                        = value_number(dpi_of(monitor) / 96.0);
    fields[3]                        = value_integer(info.rcMonitor.left);
    fields[4]                        = value_integer(info.rcMonitor.top);
    fields[5]                        = value_integer(info.rcMonitor.right - info.rcMonitor.left);
    fields[6]                        = value_integer(info.rcMonitor.bottom - info.rcMonitor.top);
    fields[7]                        = value_integer(info.rcWork.left);
    fields[8]                        = value_integer(info.rcWork.top);
    fields[9]                        = value_integer(info.rcWork.right - info.rcWork.left);
    fields[10]                       = value_integer(info.rcWork.bottom - info.rcWork.top);
    listing->items[listing->count++] = value_list(VALUE_RECORD, fields, FIELD_COUNT);
    return TRUE;
}

static CallStatus system_monitors(Call *call) {
    Listing listing = { .call  = call,
                        .items = arena_push(&call->app->call, MONITORS_MAX * sizeof(Value), alignof(Value)),
                        .ok    = true };
    if (listing.items != nullptr) {
        EnumDisplayMonitors(nullptr, nullptr, add_monitor, (LPARAM)&listing);
    }
    if (listing.items == nullptr || !listing.ok) {
        return call_misuse(call, "no memory for the monitors");
    }
    call->result = value_list(VALUE_LIST, listing.items, listing.count);
    return CALL_OK;
}

static bool is_dark(void) {
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return light == 0;
}

// GetVersionEx says what the manifest says. This one tells the truth
static DWORD build_of_windows(void) {
    typedef LONG(WINAPI * GetVersion)(OSVERSIONINFOW *);
    OSVERSIONINFOW info = { .dwOSVersionInfoSize = sizeof(info) };
    GetVersion     get  = (GetVersion)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    if (get != nullptr) {
        get(&info);
    }
    return info.dwBuildNumber;
}

static CallStatus system_info(Call *call) {
    Arena        *arena                            = &call->app->call;
    Value        *fields                           = arena_push(arena, 6 * sizeof(Value), alignof(Value));
    BOOL          has_animations                   = FALSE;
    HIGHCONTRASTW contrast                         = { .cbSize = sizeof(contrast) };
    wchar_t       language[LOCALE_NAME_MAX_LENGTH] = L"";
    GetUserDefaultLocaleName(language, LOCALE_NAME_MAX_LENGTH);
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0);
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &has_animations, 0);
    Text name = wide_to_text(arena, language, wcslen(language));
    if (fields == nullptr || name.data == nullptr) {
        return call_misuse(call, "no memory for this");
    }
    fields[0]    = value_integer(build_of_windows());
    fields[1]    = value_text(name);
    fields[2]    = value_boolean(is_dark());
    fields[3]    = value_boolean((contrast.dwFlags & HCF_HIGHCONTRASTON) != 0);
    fields[4]    = value_integer(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
    fields[5]    = value_boolean(has_animations != FALSE);
    call->result = value_list(VALUE_RECORD, fields, 6);
    return CALL_OK;
}

static CallStatus system_idle(Call *call) {
    LASTINPUTINFO info = { .cbSize = sizeof(info) };
    GetLastInputInfo(&info);
    call->result = value_number((GetTickCount() - info.dwTime) / 1000.0); // Right also when the numbers start over
    return CALL_OK;
}

// ---- How busy it is

typedef struct {
    App  *app;
    Meter meter;
} MeterObject;

static void destroy_meter(void *object) {
    MeterObject *meter = object;
    app_free(meter->app, meter, sizeof(*meter));
}

static const ObjectType METER = { .name = "Meter", .destroy = destroy_meter };

static CallStatus system_meter(Call *call) {
    MeterObject *meter = app_allocate(call->app, sizeof(*meter));
    if (meter == nullptr) {
        return call_misuse(call, "no memory for a meter");
    }
    meter->app = call->app;
    meter_start(&meter->meter);
    return call_return_object(call, &METER, meter);
}

static CallStatus meter_read_all(Call *call) {
    constexpr int  COUNT   = 8;
    MeterObject   *meter   = call->arguments[0].object;
    const Reading *reading = meter_read(&meter->meter);
    size_t         count   = (size_t)reading->core_count;
    Value         *fields  = arena_push(&call->app->call, (COUNT + count) * sizeof(Value), alignof(Value));
    if (fields == nullptr) {
        return call_misuse(call, "no memory for the reading");
    }
    Value *cores = fields + COUNT;
    for (size_t i = 0; i < count; i++) {
        cores[i] = value_number(reading->cores[i]);
    }
    fields[0]    = value_number(reading->cpu);
    fields[1]    = value_list(VALUE_LIST, cores, count);
    fields[2]    = value_integer((int64_t)reading->memory);
    fields[3]    = value_integer((int64_t)reading->memory_total);
    fields[4]    = value_number(reading->disk_read);
    fields[5]    = value_number(reading->disk_written);
    fields[6]    = value_number(reading->received);
    fields[7]    = value_number(reading->sent);
    call->result = value_list(VALUE_RECORD, fields, COUNT);
    return CALL_OK;
}

static const Function FUNCTIONS[] = {
    { "monitors", system_monitors, "", "Monitor[]", nullptr, "Lists the monitors." },
    { "info", system_info, "", "SystemInfo", nullptr, "Tells what Windows is set to." },
    { "idle", system_idle, "", "number", nullptr, "Seconds since the user has last used the keyboard or the mouse." },
    { "meter", system_meter, "", "Meter", nullptr,
      "Starts to measure how busy the PC is. Each meter counts for itself, so two parts of an app do not disturb each "
      "other." },
    { "Meter:read", meter_read_all, "", "Reading", nullptr,
      "Tells about the time since the last `read`, or since the meter was made. Within a tenth of a second, it is the "
      "same reading again. Takes about 2 ms, so once a second costs nothing that can be measured." },
};
static const RecordType RECORDS[] = {
    { "Monitor",
      "name: string, is_primary: boolean, scale: number, x: integer, y: integer, width: integer, height: integer, "
      "work_x: integer, work_y: integer, work_width: integer, work_height: integer",
      "A monitor, in pixels. The part that the taskbar leaves free begins with `work_`. `scale` is 1.5 for 150%." },
    { "SystemInfo",
      "build: integer, language: string, is_dark: boolean, is_high_contrast: boolean, processors: integer, "
      "has_animations: boolean",
      "`build` is the version of Windows: 22000 and later is Windows 11. `language` is such as `en-US`. Without "
      "`has_animations`, everything should change at once: the user has turned them off." },
    { "Reading",
      "cpu: number, cores: number[], memory: integer, memory_total: integer, disk_read: number, disk_written: number, "
      "received: number, sent: number",
      "`cpu` is from 0 to 1, for all processors together, and `cores` for each one. `memory` is what is in use, in "
      "bytes. "
      "The others are bytes per second: of all drives that are built in, and of all network adapters." },
    {},
};

const Module SYSTEM_MODULE = {
    .name           = "system",
    .help           = "The PC and how it is set up.",
    .types          = (const ObjectType *const[]){ &METER, nullptr },
    .records        = RECORDS,
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
