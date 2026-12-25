#include "kernel/job.h"
#include "modules/modules.h"

#include <windows.h>

constexpr size_t TEXT_MAX = 64 << 20;
constexpr int    TRIES    = 20; // Another program may have it open, usually for a moment
constexpr DWORD  PAUSE_MS = 25;

typedef struct {
    Job  job;
    Text text;
} ClipboardJob;

// Windows takes text only from a program with a window. This one is never shown, and only lives as long as the job
static HWND open_clipboard(Job *job, const char *op) {
    HWND window = CreateWindowExW(0, L"Static", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (window == nullptr) {
        job_fail_os(job, op, GetLastError());
        return nullptr;
    }
    for (int i = 0; !OpenClipboard(window); i++) {
        if (i == TRIES || WaitForSingleObject(job->stop, PAUSE_MS) == WAIT_OBJECT_0) {
            job_fail(job, "busy", op, "another program is using the clipboard");
            DestroyWindow(window);
            return nullptr;
        }
    }
    return window;
}

static void read_work(Job *job) {
    HWND window = open_clipboard(job, "read");
    if (window == nullptr) {
        return;
    }
    HANDLE         memory = GetClipboardData(CF_UNICODETEXT);
    const wchar_t *text   = memory != nullptr ? GlobalLock(memory) : nullptr;
    if (text != nullptr) {
        size_t length = wcsnlen(text, GlobalSize(memory) / sizeof(wchar_t)); // Some programs forget the end
        int    bytes  = length <= TEXT_MAX / 3
                            ? WideCharToMultiByte(CP_UTF8, 0, text, (int)length, nullptr, 0, nullptr, nullptr)
                            : -1;
        if (bytes < 0) {
            job_fail(job, "too_large", "read", "there is more than %zu MB of text", TEXT_MAX >> 20);
        } else if (job_grow(job, (size_t)bytes)) {
            WideCharToMultiByte(CP_UTF8, 0, text, (int)length, job->block, bytes, nullptr, nullptr);
            job->result = job_take_block(job, (size_t)bytes);
        }
        GlobalUnlock(memory);
    } // Otherwise there is no text, and the result stays nil
    CloseClipboard();
    DestroyWindow(window);
}

static void write_work(Job *base) {
    ClipboardJob *job = (ClipboardJob *)base;
    int           length =
        job->text.length > 0 ? MultiByteToWideChar(CP_UTF8, 0, job->text.data, (int)job->text.length, nullptr, 0) : 0;
    HGLOBAL  memory = GlobalAlloc(GMEM_MOVEABLE, ((size_t)length + 1) * sizeof(wchar_t));
    wchar_t *copy   = memory != nullptr ? GlobalLock(memory) : nullptr;
    HWND     window = nullptr;
    if (copy == nullptr) {
        job_fail(base, "no_memory", "write", "no memory for the text");
    } else {
        MultiByteToWideChar(CP_UTF8, 0, job->text.data, (int)job->text.length, copy, length);
        copy[length] = 0;
        GlobalUnlock(memory);
        window = open_clipboard(base, "write");
    }
    bool ok = window != nullptr && EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory) != nullptr;
    if (window != nullptr) {
        if (!ok) {
            job_fail_os(base, "write", GetLastError());
        }
        CloseClipboard();
        DestroyWindow(window);
    }
    if (!ok && memory != nullptr) {
        GlobalFree(memory); // Otherwise it belongs to Windows now
    }
}

static CallStatus clipboard_read(Call *call) {
    return job_start(call, job_create(call, sizeof(Job), read_work));
}

static CallStatus clipboard_write(Call *call) {
    Text text = call->arguments[0].text;
    if (text.length > 0 && memchr(text.data, 0, text.length) != nullptr) {
        return call_misuse(call, "text for the clipboard must not have a zero in it");
    }
    ClipboardJob *job = job_create(call, sizeof(*job), write_work);
    if (job != nullptr) {
        job->text = job_copy(&job->job, text);
    }
    return job_start(call, job != nullptr ? &job->job : nullptr);
}

static const Function FUNCTIONS[] = {
    { "read", clipboard_read, "", "later string? | error", "clipboard.read",
      "Gives the text in the clipboard, or `nil` if there is something else in it." },
    { "write", clipboard_write, "text: string", "later error", "clipboard.write", "Puts text into the clipboard." },
};

const Module CLIPBOARD_MODULE = {
    .name           = "clipboard",
    .help           = "What the user has copied.",
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
