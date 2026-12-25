#include "base/log.h"

#include <stdio.h>

void log_write(const char *app, const char *level, Text message) {
    fprintf(stderr, "[%s] %s: ", app, level);
    for (size_t i = 0; i < message.length; i++) {
        unsigned char c = (unsigned char)message.data[i];
        if (c == '\n') {
            fputs("\n    ", stderr);
        } else {
            fputc((c < ' ' && c != '\t') || c == 0x7F ? ' ' : c, stderr);
        }
    }
    fputc('\n', stderr);
}
