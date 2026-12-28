// Lets Windows show what is behind a window that is partly transparent, blurred. From brim. The window has to pass
// WM_NCACTIVATE on with TRUE as its `wparam`, or Windows shows a plain color while the window is not active
#ifndef LUNETTE_BACKDROP_H
#define LUNETTE_BACKDROP_H

#include <windows.h>

bool  backdrop_available(void);      // From Windows 11 22H2 on, and as long as the user wants transparency
float backdrop_radius(float radius); // The nearest one that Windows has: 0, 4 or 8
// Windows cuts off the corners in any case. Turn it off before it gets another tint
void backdrop_set(HWND window, bool on, bool is_dark, float radius);

#endif
