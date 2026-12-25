// All modules. A new one is added here and nowhere else.
#ifndef LUNETTE_MODULES_H
#define LUNETTE_MODULES_H

#include "kernel/module.h"

extern const Module BUFFER_MODULE, LOG_MODULE;

static const Module *const MODULES[]    = { &BUFFER_MODULE, &LOG_MODULE };
constexpr size_t           MODULE_COUNT = sizeof(MODULES) / sizeof(MODULES[0]);

#endif
