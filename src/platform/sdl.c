#include "platform/sdl.h"

#include <windows.h>

static SRWLOCK g_lock = SRWLOCK_INIT;

bool sdl_start(SDL_InitFlags parts) {
    AcquireSRWLockExclusive(&g_lock);
    bool ok = SDL_InitSubSystem(parts);
    ReleaseSRWLockExclusive(&g_lock);
    return ok;
}

void sdl_stop(SDL_InitFlags parts) {
    AcquireSRWLockExclusive(&g_lock);
    SDL_QuitSubSystem(parts);
    ReleaseSRWLockExclusive(&g_lock);
}
