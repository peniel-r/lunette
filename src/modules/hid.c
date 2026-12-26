// Devices for which Windows needs no driver: controllers, buttons, displays, sensors. Not keyboards and mice, which
// Windows keeps for itself
#include "modules/channel.h"
#include "modules/modules.h"

#include <cfgmgr32.h>
#include <hidsdi.h>
#include <stdio.h>
#include <stdlib.h>

constexpr size_t ID_LENGTH   = 9; // "046d:c52b"
constexpr int    DEVICES_MAX = 512;

static const char OPEN[] = "hid.open";

static const ObjectType HID = { .name = "Hid", .destroy = channel_destroy };

static bool is_id(Text text) {
    bool ok = text.length == ID_LENGTH;
    for (size_t i = 0; i < text.length && ok; i++) {
        char c = text.data[i];
        ok     = i == 4 ? c == ':' : (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    }
    return ok;
}

// ---- Which there are

// Paths of all, one after the other, with an empty one at the end. nullptr with an error. The caller frees it
static wchar_t *list_paths(Job *job) {
    GUID  type;
    ULONG length;
    HidD_GetHidGuid(&type);
    for (int i = 0; i < 5; i++) { // One can be plugged in between the two calls
        if (CM_Get_Device_Interface_List_SizeW(&length, &type, nullptr, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) !=
            CR_SUCCESS) {
            break;
        }
        wchar_t *paths = calloc((size_t)length + 1, sizeof(wchar_t));
        if (paths == nullptr) {
            job_fail(job, "no_memory", "list", "no memory for the devices");
            return nullptr;
        }
        CONFIGRET result =
            CM_Get_Device_Interface_ListW(&type, nullptr, paths, length, CM_GET_DEVICE_INTERFACE_LIST_PRESENT);
        if (result == CR_SUCCESS) {
            return paths;
        }
        free(paths);
        if (result != CR_BUFFER_SMALL) {
            break;
        }
    }
    job_fail(job, "failed", "list", "Windows does not say which devices there are");
    return nullptr;
}

typedef struct {
    char      id[ID_LENGTH + 1];
    wchar_t   name[128];
    HIDP_CAPS caps;
} Device;

static bool look_at(HANDLE handle, Device *device) {
    HIDD_ATTRIBUTES      attributes = { .Size = sizeof(attributes) };
    PHIDP_PREPARSED_DATA data;
    if (!HidD_GetAttributes(handle, &attributes) || !HidD_GetPreparsedData(handle, &data)) {
        return false;
    }
    bool ok = HidP_GetCaps(data, &device->caps) == HIDP_STATUS_SUCCESS;
    HidD_FreePreparsedData(data);
    snprintf(device->id, sizeof(device->id), "%04x:%04x", attributes.VendorID, attributes.ProductID);
    if (!HidD_GetProductString(handle, device->name, sizeof(device->name) - sizeof(wchar_t))) {
        device->name[0] = 0;
    }
    return ok;
}

// Without access, which Windows gives also for devices that it keeps for itself
static bool look_at_path(const wchar_t *path, Device *device) {
    HANDLE handle = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    bool   ok     = handle != INVALID_HANDLE_VALUE && look_at(handle, device);
    if (handle != INVALID_HANDLE_VALUE) {
        CloseHandle(handle);
    }
    return ok;
}

static void devices_work(Job *job) {
    constexpr int FIELDS = 7;
    wchar_t      *paths  = list_paths(job);
    Value        *all    = job_values(job, DEVICES_MAX);
    size_t        count  = 0;
    for (const wchar_t *path = paths; path != nullptr && *path != 0 && all != nullptr && count < DEVICES_MAX;
         path += wcslen(path) + 1) {
        Device device = {};
        if (job_is_stopped(job)) {
            break;
        }
        if (!look_at_path(path, &device)) {
            continue; // It was pulled out, or answers nonsense
        }
        Value *fields = job_values(job, FIELDS);
        if (fields == nullptr) {
            break;
        }
        fields[0]    = value_text(job_copy(job, text_of(device.id)));
        fields[1]    = value_text(job_text(job, device.name, wcslen(device.name)));
        fields[2]    = value_integer(device.caps.UsagePage);
        fields[3]    = value_integer(device.caps.Usage);
        fields[4]    = value_integer(device.caps.InputReportByteLength);
        fields[5]    = value_integer(device.caps.OutputReportByteLength);
        fields[6]    = value_integer(device.caps.FeatureReportByteLength);
        all[count++] = value_list(VALUE_RECORD, fields, FIELDS);
    }
    free(paths);
    job->result = value_list(VALUE_LIST, all, count);
}

static CallStatus hid_devices(Call *call) {
    return job_start(call, job_create(call, sizeof(Job), devices_work));
}

// ---- Opening one

typedef struct {
    ChannelJob channel;
    int64_t    page, usage; // -1: any
} OpenJob;

static void open_work(Job *base) {
    OpenJob     *job     = (OpenJob *)base;
    Channel     *channel = job->channel.channel;
    const Grant *grant   = job->channel.grant;
    const char  *id      = job->channel.text.data;
    bool         may     = grant != nullptr && grant->is_all;
    DWORD        os      = 0;
    for (size_t i = 0; grant != nullptr && i < grant->count && !may; i++) {
        may = _stricmp(grant->values[i].data, id) == 0;
    }
    if (!may) {
        job_fail(base, "denied", "open", "'%s' in app.toml does not list %s", OPEN, id);
        return;
    }
    wchar_t *paths = list_paths(base);
    for (const wchar_t *path = paths;
         path != nullptr && *path != 0 && channel->handle == INVALID_HANDLE_VALUE && !job_is_stopped(base);
         path += wcslen(path) + 1) {
        Device device = {};
        if (!look_at_path(path, &device) || _stricmp(device.id, id) != 0 ||
            (job->page >= 0 && device.caps.UsagePage != job->page) ||
            (job->usage >= 0 && device.caps.Usage != job->usage)) {
            continue;
        }
        channel->handle  = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                       OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        os               = channel->handle == INVALID_HANDLE_VALUE ? GetLastError() : 0;
        channel->input   = device.caps.InputReportByteLength;
        channel->output  = device.caps.OutputReportByteLength;
        channel->feature = device.caps.FeatureReportByteLength;
    }
    free(paths);
    if (os == ERROR_ACCESS_DENIED) {
        job_fail(base, "denied", "open", "Windows keeps %s for itself, as all keyboards and mice", id);
    } else if (os != 0) {
        job_fail_os(base, "open", os);
    } else if (channel->handle == INVALID_HANDLE_VALUE) {
        job_fail(base, "not_found", "open", "there is no device %s", id);
    }
}

static CallStatus open_finish(Job *job, Call *call) {
    return channel_opened(job, call, &HID);
}

static CallStatus hid_open(Call *call) {
    if (!is_id(call->arguments[0].text)) {
        return call_fail(call, "invalid", "open", "a device has an id such as 046d:c52b");
    }
    OpenJob *job = (OpenJob *)channel_open(call, sizeof(*job), "device", OPEN, open_work);
    if (job != nullptr) {
        job->channel.job.finish = open_finish;
        job->page               = call->arguments[1].kind != VALUE_NONE ? call->arguments[1].integer : -1;
        job->usage              = call->arguments[2].kind != VALUE_NONE ? call->arguments[2].integer : -1;
    }
    return job_start(call, job != nullptr ? &job->channel.job : nullptr);
}

// ---- Reports. The first byte of each is its number, or 0 if the device has only one kind

static void read_work(Job *base) {
    ChannelJob *job    = (ChannelJob *)base;
    uint32_t    size   = job->channel->input;
    char       *report = size > 0 ? job_push(base, size, 1) : nullptr;
    DWORD       done   = 0;
    if (size == 0) {
        job_fail(base, "invalid", "read", "this device sends nothing");
    } else if (report != nullptr && channel_has_event(job) &&
               channel_complete(job, ReadFile(job->channel->handle, report, size, nullptr, &job->overlapped),
                                channel_deadline(job), &done)) {
        base->result = value_text((Text){ report, done });
    }
}

// As long as Windows wants it. nullptr with an error if it is longer
static char *fill(ChannelJob *job, uint32_t size) {
    if (job->text.length == 0 || job->text.length > size) {
        job_fail(&job->job, "invalid", "write", "a report of this device has 1 to %u bytes, not %zu", size,
                 job->text.length);
        return nullptr;
    }
    char *report = job_push(&job->job, size, 1);
    if (report != nullptr) {
        memcpy(report, job->text.data, job->text.length);
    }
    return report;
}

static void write_work(Job *base) {
    ChannelJob *job    = (ChannelJob *)base;
    char       *report = fill(job, job->channel->output);
    DWORD       done;
    if (report != nullptr && channel_has_event(job)) {
        channel_complete(job, WriteFile(job->channel->handle, report, job->channel->output, nullptr, &job->overlapped),
                         channel_deadline(job), &done);
    }
}

static void feature_work(Job *base) {
    ChannelJob *job    = (ChannelJob *)base;
    uint32_t    size   = job->channel->feature;
    char       *report = size > 0 ? job_push(base, size, 1) : nullptr;
    if (size == 0) {
        job_fail(base, "invalid", "read", "this device has no feature reports");
    } else if (report != nullptr) {
        report[0] = (char)job->count;
        if (HidD_GetFeature(job->channel->handle, report, size)) {
            base->result = value_text((Text){ report, size });
        } else {
            job_fail_os(base, "read", GetLastError());
        }
    }
}

static void set_feature_work(Job *base) {
    ChannelJob *job    = (ChannelJob *)base;
    char       *report = fill(job, job->channel->feature);
    if (report != nullptr && !HidD_SetFeature(job->channel->handle, report, job->channel->feature)) {
        job_fail_os(base, "write", GetLastError());
    }
}

static CallStatus hid_read(Call *call) {
    return channel_start(call, CHANNEL_READS, 1, read_work, (Text){}, 0);
}

static CallStatus hid_write(Call *call) {
    return channel_start(call, CHANNEL_WRITES, 2, write_work, call->arguments[1].text, 0);
}

static CallStatus hid_feature(Call *call) {
    int64_t number = call->arguments[1].kind != VALUE_NONE ? call->arguments[1].integer : 0;
    if (number < 0 || number > 255) {
        return call_misuse(call, "the number of a report is from 0 to 255");
    }
    return channel_start(call, CHANNEL_USES, 0, feature_work, (Text){}, (size_t)number);
}

static CallStatus hid_set_feature(Call *call) {
    return channel_start(call, CHANNEL_USES, 0, set_feature_work, call->arguments[1].text, 0);
}

static const Function FUNCTIONS[] = {
    { "devices", hid_devices, "", "later HidDevice[] | error", nullptr,
      "Lists the HID devices of this PC. One that does several things appears several times with the same id." },
    { "open", hid_open, "id: string, usage_page?: integer, usage?: integer", "later Hid | error", nullptr,
      "Opens a device by its id, such as `046d:c52b`. `hid.open` in app.toml has to list it. The other two choose one "
      "of several with the same id. Windows keeps keyboards and mice for itself." },
    { "Hid:read", hid_read, "timeout?: number", "later string | error", nullptr,
      "Waits for a report. Its first byte is its number, or 0 if the device has only one kind." },
    { "Hid:write", hid_write, "report: string, timeout?: number", "later error", nullptr,
      "Sends a report, which begins with its number. Bytes that are missing at the end are 0." },
    { "Hid:feature", hid_feature, "number?: integer", "later string | error", nullptr,
      "Reads a feature report, which many devices have for their settings." },
    { "Hid:set_feature", hid_set_feature, "report: string", "later error", nullptr,
      "Writes a feature report, which begins with its number." },
};

static const RecordType RECORDS[] = {
    { "HidDevice",
      "id: string, name: string, usage_page: integer, usage: integer, input_size: integer, output_size: integer, "
      "feature_size: integer",
      "`id` is made of the numbers of maker and product. `usage_page` and `usage` say what it is for, by the tables of "
      "usb.org. The sizes are those of its longest reports, with the byte for their number." },
    {},
};

static bool check_id(Text text, Error *error) {
    return is_id(text) || error_set(error, "invalid", "check", "'%s' is no HID device, such as 046d:c52b", text.data);
}
static const Scope SCOPES[] = {
    { OPEN, check_id, "ids of devices, such as `046d:c52b`" },
    {},
};

const Module HID_MODULE = {
    .name           = "hid",
    .help           = "Talks to HID devices, such as controllers, buttons, displays and sensors.",
    .types          = (const ObjectType *const[]){ &HID, nullptr },
    .records        = RECORDS,
    .scopes         = SCOPES,
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
