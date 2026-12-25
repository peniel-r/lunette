#include "modules/modules.h"

#include <stdio.h>

static CallStatus write_line(const Call *call, const char *level) {
    Text message = call->arguments[0].text;
    fprintf(stderr, "[%s] %s: ", call->app->name, level);
    for (size_t i = 0; i < message.length; i++) { // One message is one line, and cannot send commands to a terminal
        unsigned char c = (unsigned char)message.data[i];
        fputc(c < ' ' && c != '\t' ? ' ' : c == 0x7F ? ' ' : c, stderr);
    }
    fputc('\n', stderr);
    return CALL_OK;
}

static CallStatus log_info(Call *call) {
    return write_line(call, "info");
}

static CallStatus log_warn(Call *call) {
    return write_line(call, "warning");
}

static CallStatus log_error(Call *call) {
    return write_line(call, "error");
}

static const Function FUNCTIONS[] = {
    { "info", log_info, "message: string", "", nullptr, "Logs something worth knowing." },
    { "warn", log_warn, "message: string", "", nullptr, "Logs something that is probably wrong." },
    { "error", log_error, "message: string", "", nullptr, "Logs something that failed." },
};

const Module LOG_MODULE = {
    .name           = "log",
    .help           = "Messages for the developer, on standard error.",
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
