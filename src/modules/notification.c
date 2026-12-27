#include "base/wide.h"
#include "kernel/job.h"
#include "modules/modules.h"
#include "platform/winrt.h"

#include <shlobj.h>
#include <stdio.h>

constexpr size_t TEXT_MAX = 1'000;

static const unsigned char ICON_PNG[] = {
#embed "../../assets/lunette.png"
};

typedef struct Xml      Xml;
typedef struct Toast    Toast;
typedef struct Notifier Notifier;
typedef struct Manager  Manager;
typedef struct Factory  Factory;

struct Xml { // IXmlDocumentIO
    const struct {
        INSPECTABLE(Xml);
        HRESULT(WINAPI *LoadXml)(Xml *, HSTRING);
    } *lpVtbl;
};

struct Toast {
    const struct {
        INSPECTABLE(Toast);
    } *lpVtbl;
};

struct Notifier {
    const struct {
        INSPECTABLE(Notifier);
        HRESULT(WINAPI *Show)(Notifier *, Toast *);
        void *unused_hide;
        HRESULT(WINAPI *get_Setting)(Notifier *, int *);
    } *lpVtbl;
};

struct Manager {
    const struct {
        INSPECTABLE(Manager);
        void *unused_create;
        HRESULT(WINAPI *CreateToastNotifierWithId)(Manager *, HSTRING, Notifier **);
    } *lpVtbl;
};

struct Factory {
    const struct {
        INSPECTABLE(Factory);
        HRESULT(WINAPI *CreateToastNotification)(Factory *, void *document, Toast **);
    } *lpVtbl;
};

static const GUID XML_ID      = { 0x6cd0e74e, 0xee65, 0x4489, { 0x9e, 0xbf, 0xca, 0x43, 0xe8, 0x7b, 0xa6, 0x37 } };
static const GUID DOCUMENT_ID = { 0xf7f3a506, 0x1e87, 0x42d6, { 0xbc, 0xfb, 0xb8, 0xc8, 0x09, 0xfa, 0x54, 0x94 } };
static const GUID MANAGER_ID  = { 0x50ac103f, 0xd235, 0x4598, { 0xbb, 0xef, 0x98, 0xfe, 0x4d, 0x1a, 0x3a, 0xd4 } };
static const GUID FACTORY_ID  = { 0x04124b20, 0x82c6, 0x4229, { 0xb1, 0x09, 0xfd, 0x9e, 0xd4, 0x66, 0x2b, 0x53 } };

typedef struct {
    Job         job;
    const char *app;
    Text        title, text;
} ToastJob;

// As text between two tags. nullptr without memory
static const wchar_t *escape(Job *job, Text text) {
    char  *copy   = job_push(job, text.length * 6 + 1, 1);
    size_t length = 0;
    for (size_t i = 0; i < text.length && copy != nullptr; i++) {
        unsigned char c    = (unsigned char)text.data[i];
        const char   *with = c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : nullptr;
        if (with != nullptr) {
            memcpy(copy + length, with, strlen(with));
            length += strlen(with);
        } else {
            copy[length++] = c < 0x20 && c != '\n' ? ' ' : (char)c; // XML cannot have the others
        }
    }
    return copy != nullptr ? job_wide(job, (Text){ copy, length }) : nullptr;
}

static const wchar_t *write_icon(Arena *arena) {
    wchar_t *local = nullptr;
    if (FAILED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, KF_FLAG_DONT_VERIFY, nullptr, &local))) {
        return nullptr;
    }
    const wchar_t *folder = wide_format(arena, L"%ls\\Lunette", local);
    const wchar_t *path   = wide_format(arena, L"%ls\\Lunette\\lunette.png", local);
    const wchar_t *draft  = wide_format(arena, L"%ls\\Lunette\\lunette.%lu.png", local, GetCurrentThreadId());
    CoTaskMemFree(local);
    if (folder == nullptr || path == nullptr || draft == nullptr) {
        return nullptr;
    }
    WIN32_FILE_ATTRIBUTE_DATA existing = {};
    if (GetFileAttributesExW(path, GetFileExInfoStandard, &existing) && existing.nFileSizeHigh == 0 &&
        existing.nFileSizeLow == sizeof(ICON_PNG)) {
        return path;
    }
    if (!CreateDirectoryW(folder, nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        return nullptr;
    }
    HANDLE file    = CreateFileW(draft, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD  written = 0;
    bool   ok = file != INVALID_HANDLE_VALUE && WriteFile(file, ICON_PNG, (DWORD)sizeof(ICON_PNG), &written, nullptr) &&
                written == sizeof(ICON_PNG);
    if (file != INVALID_HANDLE_VALUE) {
        CloseHandle(file);
    }
    if (ok && MoveFileExW(draft, path, MOVEFILE_REPLACE_EXISTING)) {
        return path;
    }
    DeleteFileW(draft);
    return nullptr;
}

// Windows shows only notifications of programs that it knows. This makes it know the app, with its name and icon
static bool register_app(Arena *arena, const wchar_t *id, const char *name) {
    wchar_t key[200], wide[64];
    swprintf(key, 200, L"Software\\Classes\\AppUserModelId\\%ls", id);
    int length = MultiByteToWideChar(CP_UTF8, 0, name, -1, wide, 64);
    if (length <= 0 || RegSetKeyValueW(HKEY_CURRENT_USER, key, L"DisplayName", REG_SZ, wide,
                                       (DWORD)((size_t)length * sizeof(wchar_t))) != ERROR_SUCCESS) {
        return false;
    }
    const wchar_t *icon = write_icon(arena);
    if (icon != nullptr) {
        RegSetKeyValueW(HKEY_CURRENT_USER, key, L"IconUri", REG_SZ, icon,
                        (DWORD)((wcslen(icon) + 1) * sizeof(wchar_t)));
    }
    return true;
}

static HRESULT show(ToastJob *job, const wchar_t *id, const wchar_t *content) {
    Xml           *xml      = nullptr;
    IUnknown      *document = nullptr;
    Manager       *manager  = nullptr;
    Factory       *factory  = nullptr;
    Notifier      *notifier = nullptr;
    Toast         *toast    = nullptr;
    HSTRING_HEADER headers[2];
    HSTRING        texts[2];
    int            setting = 0;
    HRESULT        result  = winrt_create(L"Windows.Data.Xml.Dom.XmlDocument", &XML_ID, (void **)&xml);
#define THEN(call) result = SUCCEEDED(result) ? (call) : result
    THEN(WindowsCreateStringReference(content, (UINT32)wcslen(content), &headers[0], &texts[0]));
    THEN(WindowsCreateStringReference(id, (UINT32)wcslen(id), &headers[1], &texts[1]));
    THEN(xml->lpVtbl->LoadXml(xml, texts[0]));
    THEN(xml->lpVtbl->QueryInterface(xml, &DOCUMENT_ID, (void **)&document));
    THEN(winrt_factory(L"Windows.UI.Notifications.ToastNotificationManager", &MANAGER_ID, (void **)&manager));
    THEN(winrt_factory(L"Windows.UI.Notifications.ToastNotification", &FACTORY_ID, (void **)&factory));
    THEN(manager->lpVtbl->CreateToastNotifierWithId(manager, texts[1], &notifier));
    THEN(factory->lpVtbl->CreateToastNotification(factory, document, &toast));
    if (SUCCEEDED(result) && SUCCEEDED(notifier->lpVtbl->get_Setting(notifier, &setting)) && setting != 0) {
        job_fail(&job->job, "denied", "show", "the user has turned notifications off");
    } else {
        THEN(notifier->lpVtbl->Show(notifier, toast));
    }
#undef THEN
    RELEASE(toast);
    RELEASE(notifier);
    RELEASE(factory);
    RELEASE(manager);
    RELEASE(document);
    RELEASE(xml);
    return result;
}

static void show_work(Job *base) {
    ToastJob      *job   = (ToastJob *)base;
    const wchar_t *title = escape(base, job->title), *text = escape(base, job->text);
    const wchar_t *id = wide_format(&base->arena, L"Lunette.%hs", job->app), *content = nullptr;
    if (title != nullptr && text != nullptr) {
        content = wide_format(&base->arena,
                              L"<toast><visual><binding template=\"ToastGeneric\"><text>%ls</text><text>%ls</text>"
                              L"</binding></visual></toast>",
                              title, text);
    }
    if (id == nullptr || content == nullptr) {
        job_fail(base, "no_memory", "show", "no memory for the text");
        return;
    }
    HRESULT initialized = RoInitialize(RO_INIT_MULTITHREADED);
    if (!register_app(&base->arena, id, job->app)) {
        job_fail(base, "failed", "show", "Windows does not take the name of the app");
    } else {
        HRESULT result = show(job, id, content);
        if (FAILED(result)) {
            job_fail_os(base, "show", (uint32_t)result);
        }
    }
    if (SUCCEEDED(initialized)) {
        RoUninitialize();
    }
}

static CallStatus notification_show(Call *call) {
    bool has_text = call->arguments[1].kind != VALUE_NONE;
    if (call->arguments[0].text.length > TEXT_MAX || (has_text && call->arguments[1].text.length > TEXT_MAX)) {
        return call_misuse(call, "title and text can each have %zu bytes", TEXT_MAX);
    }
    ToastJob *job = job_create(call, sizeof(*job), show_work);
    if (job != nullptr) {
        job->app   = call->app->package->name;
        job->title = job_copy(&job->job, call->arguments[0].text);
        job->text  = has_text ? job_copy(&job->job, call->arguments[1].text) : (Text){ "", 0 };
    }
    return job_start(call, job != nullptr ? &job->job : nullptr);
}

static const Function FUNCTIONS[] = {
    { "show", notification_show, "title: string, text?: string", "later error", "notification.show",
      "Shows a notification of Windows. The first one also enters the app in `HKCU\\Software\\Classes\\AppUserModelId` "
      "of the registry, or Windows would not show it." },
};

const Module NOTIFICATION_MODULE = {
    .name           = "notification",
    .help           = "Messages that appear in the corner of the screen and stay in the notification center.",
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
