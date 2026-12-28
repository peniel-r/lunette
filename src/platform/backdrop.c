#include "platform/backdrop.h"

#include <dwmapi.h>
#include <wchar.h>

// Not all SDKs have these names
constexpr DWORD USE_DARK = 20, CORNERS = 33, BORDER_COLOR = 34, BACKDROP_TYPE = 38;
constexpr int   TYPE_NONE = 1, TYPE_ACRYLIC = 3;
constexpr int   CORNERS_SQUARE = 1, CORNERS_ROUND = 2, CORNERS_SMALL = 3;
constexpr DWORD NO_COLOR = 0xFFFFFFFE;

bool backdrop_available(void) {
    constexpr int FIRST_BUILD = 22621;
    wchar_t       build[16]   = L"";
    DWORD         size = sizeof(build), is_wanted = 1, number_size = sizeof(is_wanted);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &is_wanted, &number_size);
    return is_wanted != 0 &&
           RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"CurrentBuildNumber",
                        RRF_RT_REG_SZ, nullptr, build, &size) == ERROR_SUCCESS &&
           wcstol(build, nullptr, 10) >= FIRST_BUILD;
}

float backdrop_radius(float radius) {
    return radius <= 0 ? 0 : radius < 6 ? 4 : 8;
}

void backdrop_set(HWND window, bool on, bool is_dark, float radius) {
    BOOL    dark    = is_dark;
    int     type    = on ? TYPE_ACRYLIC : TYPE_NONE;
    int     corners = radius <= 0 ? CORNERS_SQUARE : radius < 6 ? CORNERS_SMALL : CORNERS_ROUND;
    int     others  = corners == CORNERS_SMALL ? CORNERS_ROUND : CORNERS_SMALL;
    MARGINS all = { -1, -1, -1, -1 }, none = {};
    DwmExtendFrameIntoClientArea(window, on ? &all : &none);
    DwmSetWindowAttribute(window, USE_DARK, &dark, sizeof(dark));
    DwmSetWindowAttribute(window, CORNERS, on ? &others : &corners, sizeof(corners));
    DwmSetWindowAttribute(window, BORDER_COLOR, &NO_COLOR, sizeof(NO_COLOR)); // We draw our own
    DwmSetWindowAttribute(window, BACKDROP_TYPE, &type, sizeof(type));
    if (on) {
        SendMessageW(window, WM_NCACTIVATE, TRUE, 0);
        DwmFlush(); // Windows only begins to draw it when the corners change after this. Until then it is a plain color
        DwmSetWindowAttribute(window, CORNERS, &corners, sizeof(corners));
    }
}
