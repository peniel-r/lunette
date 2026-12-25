#include "base/error.h"

#include <stdarg.h>
#include <stdio.h>
#include <windows.h>

bool error_set(Error *error, const char *code, const char *op, const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    error->code = code;
    error->op   = op;
    error->os   = 0;
    vsnprintf(error->message, sizeof(error->message), format, arguments);
    va_end(arguments);
    return false;
}

static const char *code_of(uint32_t os) {
    // An HRESULT that wraps an error of Windows
    switch ((os & 0xFFFF0000) == 0x80070000 ? os & 0xFFFF : os) {
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
        case ERROR_NOT_FOUND:
        case ERROR_DIRECTORY: // A folder that is missing or a file
            return "not_found";
        case ERROR_ACCESS_DENIED:
            return "denied";
        case ERROR_FILE_EXISTS:
        case ERROR_ALREADY_EXISTS:
            return "exists";
        case ERROR_SHARING_VIOLATION:
        case ERROR_LOCK_VIOLATION:
        case ERROR_BUSY:
            return "busy";
        case ERROR_NOT_ENOUGH_MEMORY:
        case ERROR_OUTOFMEMORY:
        case ERROR_COMMITMENT_LIMIT:
            return "no_memory";
        case ERROR_DISK_FULL:
        case ERROR_HANDLE_DISK_FULL:
            return "full";
        case ERROR_SEM_TIMEOUT:
        case WAIT_TIMEOUT:
        case ERROR_TIMEOUT:
            return "timeout";
        case ERROR_DIR_NOT_EMPTY:
            return "not_empty";
        case ERROR_BROKEN_PIPE:
        case ERROR_NO_DATA:
        case ERROR_PIPE_NOT_CONNECTED:
            return "closed";
        case ERROR_OPERATION_ABORTED:
        case ERROR_CANCELLED:
            return "cancelled";
        case ERROR_INVALID_PARAMETER:
        case ERROR_INVALID_NAME:
        case ERROR_FILENAME_EXCED_RANGE:
            return "invalid";
        default:
            return "failed";
    }
}

bool error_set_os(Error *error, const char *op, uint32_t os) {
    // Three bytes of UTF-8 for each UTF-16 unit at most, so the text always fits
    wchar_t text[sizeof(error->message) / 3];
    DWORD   length = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, os, 0, text,
                                    sizeof(text) / sizeof(text[0]), nullptr);
    if (length == 0) { // Unknown, or longer than the buffer
        error_set(error, code_of(os), op, "Windows error 0x%08X", os);
    } else {
        while (length > 0 && (text[length - 1] <= L' ' || text[length - 1] == L'.')) {
            length--;
        }
        int bytes = WideCharToMultiByte(CP_UTF8, 0, text, (int)length, error->message, sizeof(error->message) - 1,
                                        nullptr, nullptr);
        error->message[bytes] = 0;
        error->code           = code_of(os);
        error->op             = op;
    }
    error->os = os;
    return false;
}
