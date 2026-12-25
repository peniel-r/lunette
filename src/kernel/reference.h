// Writes what the descriptions of modules say, for people and for editors
#ifndef LUNETTE_REFERENCE_H
#define LUNETTE_REFERENCE_H

#include "kernel/module.h"

#include <stdio.h>

bool reference_write_markdown(FILE *file, const Module *const *modules, size_t count, Error *error);
// For the Lua language server
bool reference_write_types(FILE *file, const Module *const *modules, size_t count, Error *error);

#endif
