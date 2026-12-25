#ifndef LUNETTE_LOG_H
#define LUNETTE_LOG_H

#include "base/text.h"

// Writes "[app] level: message" to standard error. Further lines are indented, and control characters left out, so a
// message cannot pass for another one or send commands to a terminal
void log_write(const char *app, const char *level, Text message);

#endif
