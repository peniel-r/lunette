// All modules. A new one is added here and nowhere else.
#ifndef LUNETTE_MODULES_H
#define LUNETTE_MODULES_H

#include "kernel/module.h"

extern const Module ASYNC_MODULE, JSON_MODULE; // In src/bind, because they handle values of Lua
extern const Module BUFFER_MODULE, CLIPBOARD_MODULE, FS_MODULE, GAMEPAD_MODULE, GPU_MODULE, LOG_MODULE, NET_MODULE,
    NOTIFICATION_MODULE, PIPE_MODULE, POWER_MODULE, PROCESS_MODULE, SYSTEM_MODULE, TIME_MODULE, UI_MODULE;

static const Module *const MODULES[] = {
    &ASYNC_MODULE,   &BUFFER_MODULE, &CLIPBOARD_MODULE, &FS_MODULE,           &GAMEPAD_MODULE, &GPU_MODULE,
    &JSON_MODULE,    &LOG_MODULE,    &NET_MODULE,       &NOTIFICATION_MODULE, &PIPE_MODULE,    &POWER_MODULE,
    &PROCESS_MODULE, &SYSTEM_MODULE, &TIME_MODULE,      &UI_MODULE,
};
constexpr size_t MODULE_COUNT = sizeof(MODULES) / sizeof(MODULES[0]);

#endif
