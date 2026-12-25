// All modules. A new one is added here and nowhere else.
#ifndef LUNETTE_MODULES_H
#define LUNETTE_MODULES_H

#include "kernel/module.h"

extern const Module BUFFER_MODULE, LOG_MODULE, TIME_MODULE;
extern const Module ASYNC_MODULE; // In src/bind/scheduler.c, because it handles functions of Lua

static const Module *const MODULES[]    = { &ASYNC_MODULE, &BUFFER_MODULE, &LOG_MODULE, &TIME_MODULE };
constexpr size_t           MODULE_COUNT = sizeof(MODULES) / sizeof(MODULES[0]);

#endif
