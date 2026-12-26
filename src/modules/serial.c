// Serial ports, from termica
#include "base/wide.h"
#include "modules/channel.h"
#include "modules/modules.h"

#include <setupapi.h>
#include <shlwapi.h>
#include <stdio.h>
#include <stdlib.h>

constexpr size_t NAME_MAX  = 32;
constexpr int    PORTS_MAX = 256;
constexpr DWORD  QUEUE     = 64 << 10; // What Windows keeps while nobody reads

static const char OPEN[] = "serial.open";

const ObjectType SERIAL_TYPE = { .name = "Serial", .destroy = channel_destroy };

// "COM3", but no path, which would open any other device
static bool is_name(Text text) {
    bool ok = text.length > 0 && text.length < NAME_MAX;
    for (size_t i = 0; i < text.length && ok; i++) {
        char c = text.data[i];
        ok     = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' ||
                 c == '.';
    }
    return ok;
}

// ---- Which there are

typedef struct {
    wchar_t name[NAME_MAX], description[160];
} Port;

typedef struct {
    Job  job;
    Port ports[PORTS_MAX];
    int  count;
} PortsJob;

// Digits count as numbers, so COM3 comes before COM10
static int compare(const void *a, const void *b) {
    return StrCmpLogicalW(((const Port *)a)->name, ((const Port *)b)->name);
}

// Such as "USB Serial Port (COM3)"
static void describe(PortsJob *job) {
    static const GUID PORTS_CLASS = { 0x4d36e978, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };
    SP_DEVINFO_DATA   device      = { .cbSize = sizeof(device) };
    HDEVINFO          devices     = SetupDiGetClassDevsW(&PORTS_CLASS, nullptr, nullptr, DIGCF_PRESENT);
    for (DWORD i = 0; devices != INVALID_HANDLE_VALUE && SetupDiEnumDeviceInfo(devices, i, &device); i++) {
        wchar_t name[NAME_MAX] = L"", description[160] = L"";
        DWORD   size = sizeof(name) - sizeof(name[0]);
        HKEY    key  = SetupDiOpenDevRegKey(devices, &device, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_QUERY_VALUE);
        if (key == INVALID_HANDLE_VALUE) {
            continue;
        }
        LSTATUS status = RegQueryValueExW(key, L"PortName", nullptr, nullptr, (BYTE *)name, &size);
        RegCloseKey(key);
        if (status != ERROR_SUCCESS ||
            !SetupDiGetDeviceRegistryPropertyW(devices, &device, SPDRP_FRIENDLYNAME, nullptr, (BYTE *)description,
                                               sizeof(description) - sizeof(description[0]), nullptr)) {
            continue;
        }
        for (int port = 0; port < job->count; port++) {
            if (_wcsicmp(job->ports[port].name, name) == 0) {
                memcpy(job->ports[port].description, description, sizeof(description));
            }
        }
    }
    if (devices != INVALID_HANDLE_VALUE) {
        SetupDiDestroyDeviceInfoList(devices);
    }
}

static void ports_work(Job *base) {
    PortsJob *job = (PortsJob *)base;
    HKEY      key;
    // Every driver, also of ports that no hardware has, enters its ports here
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_QUERY_VALUE, &key) ==
        ERROR_SUCCESS) {
        for (DWORD i = 0; job->count < PORTS_MAX; i++) {
            wchar_t  value[256];
            wchar_t *name   = job->ports[job->count].name;
            DWORD    length = 256, size = sizeof(job->ports[0].name) - sizeof(wchar_t), type = 0;
            LSTATUS  status = RegEnumValueW(key, i, value, &length, nullptr, &type, (BYTE *)name, &size);
            if (status != ERROR_SUCCESS && status != ERROR_MORE_DATA) {
                break;
            }
            job->count += status == ERROR_SUCCESS && type == REG_SZ && name[0] != 0;
        }
        RegCloseKey(key);
        describe(job);
        qsort(job->ports, (size_t)job->count, sizeof(Port), compare);
    }
    Value *all = job_values(base, (size_t)job->count), *fields = job_values(base, (size_t)job->count * 2);
    for (int i = 0; i < job->count && all != nullptr && fields != nullptr; i++, fields += 2) {
        const Port *port = &job->ports[i];
        fields[0]        = value_text(job_text(base, port->name, wcslen(port->name)));
        fields[1]        = value_text(job_text(base, port->description, wcslen(port->description)));
        all[i]           = value_list(VALUE_RECORD, fields, 2);
    }
    base->result = value_list(VALUE_LIST, all, (size_t)job->count);
}

static CallStatus serial_ports(Call *call) {
    return job_start(call, job_create(call, sizeof(PortsJob), ports_work));
}

// ---- Opening one

typedef struct {
    ChannelJob channel;
    DCB        settings;
} OpenJob;

static void open_work(Job *base) {
    OpenJob     *job     = (OpenJob *)base;
    Channel     *channel = job->channel.channel;
    const Grant *grant   = job->channel.grant;
    const char  *name    = job->channel.text.data;
    bool         may     = grant != nullptr && grant->is_all;
    for (size_t i = 0; grant != nullptr && i < grant->count && !may; i++) {
        may = _stricmp(grant->values[i].data, name) == 0;
    }
    if (!may) {
        job_fail(base, "denied", "open", "'%s' in app.toml does not list %s", OPEN, name);
        return;
    }
    wchar_t *path = wide_format(&base->arena, L"\\\\.\\%hs", name);
    if (path == nullptr) {
        job_fail(base, "no_memory", "open", "no memory for the name");
        return;
    }
    channel->handle =
        CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (channel->handle == INVALID_HANDLE_VALUE) {
        DWORD os = GetLastError();
        if (os == ERROR_FILE_NOT_FOUND) {
            job_fail(base, "not_found", "open", "there is no port %s", name);
        } else if (os == ERROR_ACCESS_DENIED || os == ERROR_SHARING_VIOLATION) {
            job_fail(base, "busy", "open", "another program uses %s", name);
        } else {
            job_fail_os(base, "open", os);
        }
        return;
    }
    // A read ends as soon as something is there. How long it may wait is up to channel_complete
    COMMTIMEOUTS timeouts = { .ReadIntervalTimeout        = MAXDWORD,
                              .ReadTotalTimeoutMultiplier = MAXDWORD,
                              .ReadTotalTimeoutConstant   = MAXDWORD - 1 };
    DCB          settings = { .DCBlength = sizeof(settings) };
    if (GetFileType(channel->handle) != FILE_TYPE_CHAR || !GetCommState(channel->handle, &settings)) {
        job_fail(base, "invalid", "open", "%s is no serial port", name);
        return;
    }
    job->settings.XonLim  = settings.XonLim;
    job->settings.XoffLim = settings.XoffLim;
    if (!SetCommState(channel->handle, &job->settings)) {
        job_fail(base, "invalid", "open", "%s does not support these settings", name);
    } else if (!SetCommTimeouts(channel->handle, &timeouts)) {
        job_fail_os(base, "open", GetLastError());
    } else {
        SetupComm(channel->handle, QUEUE, QUEUE);
        PurgeComm(channel->handle, PURGE_RXCLEAR | PURGE_TXCLEAR);
    }
}

static CallStatus open_finish(Job *job, Call *call) {
    return channel_opened(job, call, &SERIAL_TYPE);
}

static int find(Text text, const char *const *names, int count) {
    int i = 0;
    while (i < count && !text_equals(text, names[i])) {
        i++;
    }
    return i;
}

// False with a message in `reason`
static bool read_settings(const Value *options, DCB *settings, const char **reason) {
    static const char *const PARITIES[] = { "none", "odd", "even", "mark", "space" }; // NOPARITY to SPACEPARITY
    static const char *const FLOWS[]    = { "none", "xonxoff", "rtscts", "dsrdtr" };
    enum { NONE, XONXOFF, RTSCTS, DSRDTR };
    enum { BAUD, DATA_BITS, PARITY, STOP_BITS, FLOW, DTR, RTS };
    static const Value NOTHING[RTS + 1];
    const Value       *fields = options->kind == VALUE_RECORD ? options->list.items : NOTHING;
    int64_t            baud   = fields[BAUD].kind != VALUE_NONE ? fields[BAUD].integer : 115'200;
    int64_t            bits   = fields[DATA_BITS].kind != VALUE_NONE ? fields[DATA_BITS].integer : 8;
    double             stop   = fields[STOP_BITS].kind != VALUE_NONE ? fields[STOP_BITS].number : 1;
    int                parity = fields[PARITY].kind != VALUE_NONE ? find(fields[PARITY].text, PARITIES, 5) : NOPARITY;
    int                flow   = fields[FLOW].kind != VALUE_NONE ? find(fields[FLOW].text, FLOWS, 4) : NONE;
    bool               dtr    = fields[DTR].kind == VALUE_NONE || fields[DTR].boolean;
    bool               rts    = fields[RTS].kind == VALUE_NONE || fields[RTS].boolean;
    *reason                   = baud < 50 || baud > 20'000'000 ? "baud must be from 50 to 20000000"
                                : bits < 5 || bits > 8         ? "data_bits must be from 5 to 8"
                                : parity == 5 ? "parity must be 'none', 'odd', 'even', 'mark' or 'space'"
                                : stop != 1 && stop != 1.5 && stop != 2 ? "stop_bits must be 1, 1.5 or 2"
                                : stop == 1.5 && bits != 5              ? "1.5 stop bits need 5 data bits"
                                : stop == 2 && bits == 5                ? "2 stop bits need 6 to 8 data bits"
                                : flow == 4 ? "flow must be 'none', 'xonxoff', 'rtscts' or 'dsrdtr'"
                                            : nullptr;
    if (*reason != nullptr) {
        return false;
    }
    *settings             = (DCB){ .DCBlength    = sizeof(*settings),
                                   .BaudRate     = (DWORD)baud,
                                   .ByteSize     = (BYTE)bits,
                                   .Parity       = (BYTE)parity,
                                   .StopBits     = stop == 1   ? ONESTOPBIT
                                                   : stop == 2 ? TWOSTOPBITS
                                                               : ONE5STOPBITS,
                                   .fBinary      = TRUE,
                                   .fParity      = parity != NOPARITY,
                                   .fOutxCtsFlow = flow == RTSCTS,
                                   .fOutxDsrFlow = flow == DSRDTR,
                                   .fOutX        = flow == XONXOFF,
                                   .fInX         = flow == XONXOFF,
                                   .XonChar      = 0x11,
                                   .XoffChar     = 0x13 };
    settings->fDtrControl = flow == DSRDTR ? DTR_CONTROL_HANDSHAKE : dtr ? DTR_CONTROL_ENABLE : DTR_CONTROL_DISABLE;
    settings->fRtsControl = flow == RTSCTS ? RTS_CONTROL_HANDSHAKE : rts ? RTS_CONTROL_ENABLE : RTS_CONTROL_DISABLE;
    return true;
}

static CallStatus serial_open(Call *call) {
    DCB         settings;
    const char *reason;
    if (!is_name(call->arguments[0].text)) {
        return call_fail(call, "invalid", "open", "a port has a name such as COM3");
    }
    if (!read_settings(&call->arguments[1], &settings, &reason)) {
        return call_misuse(call, "%s", reason);
    }
    OpenJob *job = (OpenJob *)channel_open(call, sizeof(*job), "port", OPEN, open_work);
    if (job != nullptr) {
        job->channel.job.finish = open_finish;
        job->settings           = settings;
    }
    return job_start(call, job != nullptr ? &job->channel.job : nullptr);
}

// ---- Its lines. These only ask the driver, which answers at once

static CallStatus serial_set_line(Call *call) {
    static const struct {
        const char *name;
        DWORD       on, off;
    } LINES[]           = { { "dtr", SETDTR, CLRDTR }, { "rts", SETRTS, CLRRTS }, { "break", SETBREAK, CLRBREAK } };
    const Channel *port = call->arguments[0].object;
    for (size_t i = 0; i < sizeof(LINES) / sizeof(LINES[0]); i++) {
        if (text_equals(call->arguments[1].text, LINES[i].name)) {
            return EscapeCommFunction(port->handle, call->arguments[2].boolean ? LINES[i].on : LINES[i].off)
                       ? CALL_OK
                       : call_fail(call, "failed", "set", "the port does not support this, or it is gone");
        }
    }
    return call_misuse(call, "the line must be 'dtr', 'rts' or 'break'");
}

static CallStatus serial_signals(Call *call) {
    static const DWORD FLAGS[] = { MS_CTS_ON, MS_DSR_ON, MS_RING_ON, MS_RLSD_ON };
    const Channel     *port    = call->arguments[0].object;
    DWORD              status  = 0;
    Value             *fields  = arena_push(&call->app->call, 4 * sizeof(Value), alignof(Value));
    if (fields == nullptr || !GetCommModemStatus(port->handle, &status)) {
        return call_fail(call, "failed", "read", "the port does not support this, or it is gone");
    }
    for (int i = 0; i < 4; i++) {
        fields[i] = value_boolean((status & FLAGS[i]) != 0);
    }
    call->result = value_list(VALUE_RECORD, fields, 4);
    return CALL_OK;
}

static const Function FUNCTIONS[] = {
    { "ports", serial_ports, "", "later SerialPort[]", nullptr, "Lists the serial ports of this PC." },
    { "open", serial_open, "name: string, options?: SerialOptions", "later Serial | error", nullptr,
      "Opens a port such as `COM3`. `serial.open` in app.toml has to list it. Only one program can have it at a "
      "time." },
    { "Serial:write", channel_write, "text: string, timeout?: number", "later error", nullptr,
      "Sends bytes as they are, and waits until they are sent." },
    { "Serial:read", channel_read, "count?: integer, timeout?: number", "later string | error", nullptr,
      "Waits until something arrives and gives what is there, at most `count` bytes. When the device was pulled out, "
      "the error has the code `closed`." },
    { "Serial:read_line", channel_read_line, "timeout?: number", "later string | error", nullptr,
      "Waits for a whole line and gives it without its line break. After `timeout` nothing is lost: the next call goes "
      "on." },
    { "Serial:set_line", serial_set_line, "line: string, on: boolean", "error", nullptr,
      "Switches `dtr`, `rts` or `break`. Many boards start again when `dtr` changes." },
    { "Serial:signals", serial_signals, "", "SerialSignals | error", nullptr,
      "Says what the device does with its lines." },
};

static const RecordType RECORDS[] = {
    { "SerialPort", "name: string, description: string",
      "`description` is what Windows calls it, such as `USB Serial Port (COM3)`, or empty." },
    { "SerialOptions",
      "baud?: integer, data_bits?: integer, parity?: string, stop_bits?: number, flow?: string, dtr?: boolean, "
      "rts?: boolean",
      "Without them: 115200 baud, 8 data bits, no parity, 1 stop bit, no flow control. `parity` is `none`, `odd`, "
      "`even`, `mark` or `space`. `flow` is `none`, `xonxoff`, `rtscts` or `dsrdtr`. `dtr` and `rts` say whether "
      "these lines are on at first." },
    { "SerialSignals", "cts: boolean, dsr: boolean, ring: boolean, carrier: boolean", "The lines of the device." },
    {},
};

static bool check_port(Text text, Error *error) {
    return is_name(text) || error_set(error, "invalid", "check", "'%s' is no serial port, such as COM3", text.data);
}
static const Scope SCOPES[] = {
    { OPEN, check_port, "names of ports, such as `COM3`" },
    {},
};

const Module SERIAL_MODULE = {
    .name           = "serial",
    .help           = "Talks to devices at serial ports, also those that come with USB or Bluetooth.",
    .types          = (const ObjectType *const[]){ &SERIAL_TYPE, nullptr },
    .records        = RECORDS,
    .scopes         = SCOPES,
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
