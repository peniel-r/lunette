// Starts and ends parts of SDL. It counts who uses them, but not safely for several threads, so all of us do it here
#ifndef LUNETTE_SDL_H
#define LUNETTE_SDL_H

#include <SDL3/SDL.h>

// SDL takes the first thread that calls this for the main one
[[nodiscard]] bool sdl_start(SDL_InitFlags parts);
void               sdl_stop(SDL_InitFlags parts); // Those for which sdl_start returned true

#endif
