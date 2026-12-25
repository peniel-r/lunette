#include "kernel/job.h"
#include "modules/modules.h"

#include <windows.h>

#include <powrprof.h>

constexpr size_t REASON_MAX = 200;

// ---- Keeping the PC awake

typedef struct {
    App   *app;
    HANDLE request;
    bool   display;
} Awake;

static void destroy(void *object) {
    Awake *awake = object;
    CloseHandle(awake->request); // Which also ends the request
    app_free(awake->app, awake, sizeof(*awake));
}

static const ObjectType AWAKE = { .name = "Awake", .destroy = destroy };

static CallStatus power_keep_awake(Call *call) {
    wchar_t reason[REASON_MAX + 1] = L"";
    Text    text                   = call->arguments[0].text;
    if (text.length == 0 || text.length > REASON_MAX) {
        return call_misuse(call, "a reason has 1 to %zu bytes", REASON_MAX);
    }
    MultiByteToWideChar(CP_UTF8, 0, text.data, (int)text.length, reason, REASON_MAX);
    bool           display = call->arguments[1].kind != VALUE_NONE && call->arguments[1].boolean;
    REASON_CONTEXT context = { .Version = POWER_REQUEST_CONTEXT_VERSION,
                               .Flags   = POWER_REQUEST_CONTEXT_SIMPLE_STRING,
                               .Reason  = { .SimpleReasonString = reason } };
    HANDLE         request = PowerCreateRequest(&context);
    if (request == INVALID_HANDLE_VALUE || request == nullptr) {
        return call_fail_os(call, "keep awake", GetLastError());
    }
    if (!PowerSetRequest(request, PowerRequestSystemRequired) ||
        (display && !PowerSetRequest(request, PowerRequestDisplayRequired))) {
        DWORD os = GetLastError();
        CloseHandle(request);
        return call_fail_os(call, "keep awake", os);
    }
    Awake *awake = app_allocate(call->app, sizeof(*awake));
    if (awake == nullptr) {
        CloseHandle(request);
        return call_fail(call, "no_memory", "keep awake", "no memory for this");
    }
    *awake = (Awake){ call->app, request, display };
    return call_return_object(call, &AWAKE, awake);
}

// ---- State

static CallStatus power_status(Call *call) {
    constexpr BYTE      NO_BATTERY = 128, CHARGING = 8, UNKNOWN = 255;
    SYSTEM_POWER_STATUS status;
    Value              *fields = arena_push(&call->app->call, 5 * sizeof(Value), alignof(Value));
    if (fields == nullptr || !GetSystemPowerStatus(&status)) {
        return call_misuse(call, "Windows does not know the state of the power");
    }
    bool has_battery = status.BatteryFlag != UNKNOWN && (status.BatteryFlag & NO_BATTERY) == 0;
    fields[0]        = value_boolean(status.ACLineStatus != 0); // Unknown counts as plugged in: most such PCs are
    fields[1]        = value_boolean(status.SystemStatusFlag != 0);
    if (has_battery) {
        fields[2] = value_boolean((status.BatteryFlag & CHARGING) != 0);
        fields[3] = status.BatteryLifePercent != UNKNOWN ? value_integer(status.BatteryLifePercent) : (Value){};
        fields[4] = status.BatteryLifeTime != (DWORD)-1 ? value_integer(status.BatteryLifeTime) : (Value){};
    }
    call->result = value_list(VALUE_RECORD, fields, 5);
    return CALL_OK;
}

// ---- Sleep and the like

typedef enum { LOCK, SLEEP, SIGN_OUT, RESTART, SHUT_DOWN } Action;

typedef struct {
    Job    job;
    Action action;
} PowerJob;

static void allow_shutdown(void) {
    HANDLE           token  = nullptr;
    TOKEN_PRIVILEGES wanted = { .PrivilegeCount = 1, .Privileges = { { .Attributes = SE_PRIVILEGE_ENABLED } } };
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, &token)) {
        if (LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &wanted.Privileges[0].Luid)) {
            AdjustTokenPrivileges(token, FALSE, &wanted, 0, nullptr, nullptr);
        }
        CloseHandle(token);
    }
}

// None of them forces programs to end, so the user can still save
static void act_work(Job *job) {
    constexpr DWORD REASON = SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_FLAG_PLANNED;
    BOOL            ok     = FALSE;
    allow_shutdown();
    switch (((PowerJob *)job)->action) {
        case LOCK:
            ok = LockWorkStation();
            break;
        case SLEEP:
            ok = SetSuspendState(FALSE, FALSE, FALSE); // Returns after the PC has woken up
            break;
        case SIGN_OUT:
            ok = ExitWindowsEx(EWX_LOGOFF, REASON);
            break;
        case RESTART:
            ok = ExitWindowsEx(EWX_REBOOT, REASON);
            break;
        case SHUT_DOWN:
            ok = ExitWindowsEx(EWX_POWEROFF | EWX_HYBRID_SHUTDOWN, REASON);
            break;
    }
    if (!ok) {
        job_fail_os(job, "act", GetLastError());
    }
}

static CallStatus act(Call *call, Action action) {
    PowerJob *job = job_create(call, sizeof(*job), act_work);
    if (job != nullptr) {
        job->action = action;
    }
    return job_start(call, job != nullptr ? &job->job : nullptr);
}

static CallStatus power_lock(Call *call) {
    return act(call, LOCK);
}

static CallStatus power_sleep(Call *call) {
    return act(call, SLEEP);
}

static CallStatus power_sign_out(Call *call) {
    return act(call, SIGN_OUT);
}

static CallStatus power_restart(Call *call) {
    return act(call, RESTART);
}

static CallStatus power_shut_down(Call *call) {
    return act(call, SHUT_DOWN);
}

static const Function FUNCTIONS[] = {
    { "status", power_status, "", "PowerStatus", nullptr, "Tells about the battery and the power supply." },
    { "keep_awake", power_keep_awake, "reason: string, display?: boolean", "Awake | error", "power.keep_awake",
      "Keeps the PC from going to sleep until the result is closed, and with `display` also the screen on. `powercfg "
      "/requests` shows the reason." },
    { "lock", power_lock, "", "later error", "power.control", "Locks the PC." },
    { "sleep", power_sleep, "", "later error", "power.control", "Puts the PC to sleep. Goes on when it has woken up." },
    { "sign_out", power_sign_out, "", "later error", "power.control",
      "Signs the user out. Programs can ask to save first, here and with the next two." },
    { "restart", power_restart, "", "later error", "power.control", "Restarts the PC." },
    { "shut_down", power_shut_down, "", "later error", "power.control", "Shuts the PC down." },
};
static const RecordType RECORDS[] = {
    { "PowerStatus", "plugged_in: boolean, saver: boolean, charging?: boolean, percent?: integer, seconds?: integer",
      "`saver` is true while Windows saves energy. Without a battery the last three are missing. `seconds` is how long "
      "it will last, if Windows knows." },
    {},
};

const Module POWER_MODULE = {
    .name           = "power",
    .help           = "Battery, sleep and shutting down.",
    .types          = (const ObjectType *const[]){ &AWAKE, nullptr },
    .records        = RECORDS,
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
