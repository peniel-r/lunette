// What went wrong outside of the program, such as a file that does not exist
#ifndef LUNETTE_ERROR_H
#define LUNETTE_ERROR_H

#include <stdint.h>

typedef struct {
    const char *code; // For programs, such as "not_found". A constant. nullptr: no error
    const char *op;   // What was tried, such as "open". A constant
    uint32_t    os;   // The number from Windows, or 0
    char        message[256];
} Error;

// Both return false, for `return error_set(...)`
[[gnu::format(printf, 4, 5)]] bool error_set(Error *error, const char *code, const char *op, const char *format, ...);
// From GetLastError or an HRESULT
bool error_set_os(Error *error, const char *op, uint32_t os);

#endif
