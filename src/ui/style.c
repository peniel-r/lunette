// The colors of all controls: what Windows wants, and what follows from its accent color. The rules, with their
// numbers, are those of AppDesign: M2 for surfaces, M3 for what holds input, M5 for what can be clicked, W1 and W4
#include "ui/ui.h"

#include <math.h>

// ---- What Windows wants

static uint32_t system_color(int index) {
    COLORREF color = GetSysColor(index);
    return 0xFF000000 | (uint32_t)GetRValue(color) << 16 | (uint32_t)GetGValue(color) << 8 | GetBValue(color);
}

static bool is_contrast(void) {
    HIGHCONTRASTW contrast = { .cbSize = sizeof(contrast) };
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
           (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

static DWORD read_number(const wchar_t *key, const wchar_t *name, DWORD otherwise) {
    DWORD value = 0, size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS
               ? value
               : otherwise;
}

// `own` is the one that the user has chosen, and `shade` the one for texts and marks
static void read_accent(bool is_dark, uint32_t *own, uint32_t *shade) {
    // Eight colors as R, G, B, 0: three lighter shades, the accent color, three darker ones, and another color
    enum { LIGHTER = 1, OWN = 3, DARKER = 4 };
    BYTE  shades[32];
    DWORD size = sizeof(shades);
    *own       = 0xFF0078D4;
    *shade     = is_dark ? 0xFF4CC2FF : 0xFF005FB8;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent",
                     L"AccentPalette", RRF_RT_REG_BINARY, nullptr, shades, &size) == ERROR_SUCCESS &&
        size == sizeof(shades)) {
        const BYTE *a = shades + OWN * 4, *b = shades + (is_dark ? LIGHTER : DARKER) * 4;
        *own   = 0xFF000000 | (uint32_t)a[0] << 16 | (uint32_t)a[1] << 8 | a[2];
        *shade = 0xFF000000 | (uint32_t)b[0] << 16 | (uint32_t)b[1] << 8 | b[2];
    }
}

float text_scale_get(void) {
    DWORD percent = read_number(L"Software\\Microsoft\\Accessibility", L"TextScaleFactor", 100);
    return (float)(percent < 100 ? 100 : percent > 225 ? 225 : percent) / 100;
}

// ---- Calculating with colors

uint32_t color_mix(uint32_t from, uint32_t to, float part) {
    uint32_t result = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        float a = (float)(from >> shift & 255), b = (float)(to >> shift & 255);
        result |= (uint32_t)lroundf(a + (b - a) * part) << shift;
    }
    return result;
}

static float linear(uint32_t channel) {
    float c = (float)(channel & 255) / 255;
    return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

static float luminance(uint32_t color) {
    return 0.2126f * linear(color >> 16) + 0.7152f * linear(color >> 8) + 0.0722f * linear(color);
}

float color_contrast(uint32_t a, uint32_t b) {
    float x = luminance(a) + 0.05f, y = luminance(b) + 0.05f;
    return x > y ? x / y : y / x;
}

typedef struct {
    float hue, saturation, lightness; // 0 to 360, and 0 to 1
} Hsl;

static Hsl to_hsl(uint32_t color) {
    float r = (float)(color >> 16 & 255) / 255, g = (float)(color >> 8 & 255) / 255, b = (float)(color & 255) / 255;
    float high = fmaxf(r, fmaxf(g, b)), low = fminf(r, fminf(g, b)), range = high - low, both = high + low;
    if (range == 0) {
        return (Hsl){ 0, 0, high };
    }
    float hue = high == r ? (g - b) / range : high == g ? 2 + (b - r) / range : 4 + (r - g) / range;
    return (Hsl){ hue < 0 ? hue * 60 + 360 : hue * 60, range / (both > 1 ? 2 - both : both), both / 2 };
}

static uint32_t from_hsl(Hsl color) {
    float    reach  = color.saturation * fminf(color.lightness, 1 - color.lightness);
    uint32_t result = 0xFF;
    for (int i = 0; i < 3; i++) { // Red, green, blue
        float k = fmodf((float)(i == 0 ? 0 : i == 1 ? 8 : 4) + color.hue / 30, 12);
        float c = color.lightness - reach * fmaxf(-1, fminf(fminf(k - 3, 9 - k), 1));
        result  = result << 8 | (uint32_t)lroundf(c * 255);
    }
    return result;
}

// Yellow is chosen as often as blue, and nobody would see it on white
static uint32_t stand_out(uint32_t color, uint32_t from, bool is_dark) {
    constexpr float LEAST = 3, STEP = 0.01f;
    Hsl             hsl = to_hsl(color);
    while (color_contrast(color, from) < LEAST && (is_dark ? hsl.lightness < 1 : hsl.lightness > 0)) {
        hsl.lightness = fmaxf(0, fminf(1, hsl.lightness + (is_dark ? STEP : -STEP)));
        color         = from_hsl(hsl);
    }
    return color;
}

// ---- Styles

static Style contrast_style(void) {
    uint32_t text = system_color(COLOR_WINDOWTEXT), background = system_color(COLOR_WINDOW);
    return (Style){ .background   = background,
                    .pastel       = background,
                    .frost        = background,
                    .text         = text,
                    .dim          = text,
                    .disabled     = system_color(COLOR_GRAYTEXT),
                    .field        = background,
                    .control      = background,
                    .hovered      = background,
                    .pressed      = background,
                    .border       = text,
                    .mark         = text,
                    .accent       = system_color(COLOR_HIGHLIGHT),
                    .on_accent    = system_color(COLOR_HIGHLIGHTTEXT),
                    .selection    = system_color(COLOR_HIGHLIGHT),
                    .on_selection = system_color(COLOR_HIGHLIGHTTEXT),
                    .focus        = text,
                    .is_contrast  = true };
}

static uint32_t disabled_color(uint32_t text, uint32_t background) {
    constexpr float OPACITY = 0.4f;
    return color_mix(background | 0xFF000000, text, OPACITY);
}

Style style_make(uint32_t accent, uint32_t tint, bool is_dark) {
    constexpr uint32_t DARK_INK = 0xFF14171C, LIGHT_INK = 0xFFF2F4F8, WHITE = 0xFFFFFFFF, BLACK = 0xFF000000;
    constexpr float FULL = 0.5f; // From this saturation on, surfaces have their whole tint. A gray one leaves them gray
    Hsl             from = to_hsl(tint);
    float           part = fminf(1, from.saturation / FULL), much = (is_dark ? 0.17f : 0.42f) * part;
    Style           style = { .background = from_hsl((Hsl){ from.hue, much, is_dark ? 0.12f : 0.97f }),
                              .text       = is_dark ? LIGHT_INK : DARK_INK,
                              .dim        = from_hsl((Hsl){ from.hue, 0.10f * part, is_dark ? 0.68f : 0.38f }),
                              // Deeper than the window, while what can be clicked is above it
                              .field   = from_hsl((Hsl){ from.hue, much, is_dark ? 0.09f : 0.94f }),
                              .control = from_hsl((Hsl){ from.hue, much, is_dark ? 0.17f : 0.995f }),
                              .hovered = from_hsl((Hsl){ from.hue, much, is_dark ? 0.22f : 0.955f }),
                              .pressed = from_hsl((Hsl){ from.hue, much, is_dark ? 0.27f : 0.915f }),
                              .border  = is_dark ? 0x26FFFFFF : 0x26000000,
                              .mark    = from_hsl((Hsl){ from.hue, 0.10f * part, is_dark ? 0.58f : 0.48f }),
                              .is_dark = is_dark };
    style.pastel          = style.background;
    style.frost           = from_hsl((Hsl){ from.hue, much, is_dark ? 0.16f : 0.95f });
    style.disabled        = disabled_color(style.text, style.background);
    style.accent          = stand_out(accent | 0xFF000000, is_dark ? style.control : style.field, is_dark);
    style.on_accent    = color_contrast(style.accent, WHITE) >= 4.5f      ? WHITE
                         : color_contrast(style.accent, DARK_INK) >= 4.5f ? DARK_INK
                                                                          : BLACK; // Always enough where white is not
    style.selection    = style.accent;
    style.on_selection = style.on_accent;
    style.focus        = style.text;
    return style;
}

Style style_get(void) {
    bool is_dark =
        read_number(L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", 1) == 0;
    uint32_t own, shade;
    read_accent(is_dark, &own, &shade);
    return is_contrast() ? contrast_style() : style_make(shade, own, is_dark);
}

Style style_on(uint32_t background) {
    uint32_t brightness =
        (299 * (background >> 16 & 255) + 587 * (background >> 8 & 255) + 114 * (background & 255)) / 1000;
    bool     is_dark = brightness < 128;
    uint32_t own, shade;
    if (is_contrast()) {
        return contrast_style();
    }
    read_accent(is_dark, &own, &shade);
    Style style      = style_make(shade, background, is_dark); // The tint of the app, not one of Windows next to it
    style.background = background;
    style.pastel     = background | 0xFF000000;
    style.disabled   = disabled_color(style.text, background);
    return style;
}

// Anything can be behind it, so the tint has to do the work: with this much of it, texts can be read on black and on
// white (AppDesign, M4 and W4)
Style style_on_frost(Style style, bool is_clear) {
    constexpr uint32_t TINT     = 0xEB; // 92%
    constexpr float    STRONGER = 0.1f;
    if (!style.is_contrast) {
        style.background = is_clear ? (style.frost & 0xFFFFFF) | TINT << 24 : style.frost;
        style.disabled   = disabled_color(style.text, style.background);
    }
    if (is_clear && !style.is_contrast) { // On black, a light one is darker than any surface
        style.dim  = color_mix(style.dim, style.text, STRONGER);
        style.mark = color_mix(style.mark, style.text, STRONGER);
    }
    return style;
}
