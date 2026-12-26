// Loads the driver of the GPU on another thread, because that takes half a second. While it is loaded, gpu_create needs
// only a tenth of the time
#ifndef LUNETTE_DRIVER_H
#define LUNETTE_DRIVER_H

#include <windows.h>

typedef struct Driver Driver;

// Waits until it is loaded. nullptr without memory
[[nodiscard]] Driver *driver_open(void);
// Posts the message when it is there, or when there is none. nullptr without memory or a thread
[[nodiscard]] Driver *driver_load(HWND target, UINT message);
void                  driver_release(Driver *driver); // Waits for the thread. nullptr is fine

#endif
