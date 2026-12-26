// Tells a window when the screen has shown a frame and the next one can begin. In a thread of its own, because waiting
// for the screen would stop everything else.
#ifndef LUNETTE_CLOCK_H
#define LUNETTE_CLOCK_H

#include <windows.h>

typedef struct Clock Clock;

[[nodiscard]] Clock *clock_create(HWND target, UINT message); // nullptr without memory or a thread
void                 clock_want(Clock *clock); // Posts the message once, after the next refresh. Until then it rests
void                 clock_destroy(Clock *clock);
double               clock_rate(void); // Refreshes of the screen in a second

#endif
