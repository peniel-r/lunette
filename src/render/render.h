#ifndef LUNETTE_RENDER_H
#define LUNETTE_RENDER_H

#include <stddef.h>
#include <stdint.h>
#include <windows.h>

// The only door to Direct2D, DirectWrite and DirectComposition. Sizes and positions are in
// device-independent pixels (1/96 inch) unless a name ends in _px. Colors are 0xAARRGGBB.
// Use it from one thread. Destroy layouts, images and surfaces before their renderer.

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float x, y;
} Point;

typedef struct Renderer Renderer; // The device and the fonts, shared by all windows
typedef struct Surface  Surface;  // What one window shows
typedef struct Layout   Layout;   // Text with its place for each letter, so a redraw does not repeat that
typedef struct Image    Image;    // A picture in the size it is shown in

typedef struct {
    float x, y, width, height;
} Box;

typedef enum { FONT_BODY, FONT_STRONG, FONT_TITLE, FONT_ICON, FONT_COUNT } Font;

typedef struct {
    const wchar_t *family;
    const wchar_t *icon_family; // Replaced with the one of Windows 10 if it is not installed
    float          size;        // Of FONT_BODY and FONT_STRONG. The others follow from it
    bool           gpu;
} RendererOptions;

Renderer *renderer_create(const RendererOptions *options);
void      renderer_destroy(Renderer *renderer);

typedef enum {
    LAYOUT_LINE,      // As wide as it needs to be
    LAYOUT_SHORTENED, // One line, which ends in "…" if it is wider than `width`
    LAYOUT_WRAPPED,   // As many lines as it needs
} LayoutKind;

// nullptr without memory. All functions below accept nullptr, for no text
Layout *layout_create(Renderer *renderer, Font font, const wchar_t *text, size_t length, float width, LayoutKind kind);
void    layout_destroy(Layout *layout);
float   layout_width(const Layout *layout);
float   layout_height(const Layout *layout);
// Positions are in UTF-16 units. Where the caret is before this one; the box has no width
Box layout_caret(const Layout *layout, size_t index);
// The position whose caret is the nearest. Never one in another line than `y` is in
size_t layout_nearest(const Layout *layout, float x, float y);
// The boxes behind this text, one for each line or direction of writing. Returns how many there are, at most `max`
size_t layout_selection(const Layout *layout, size_t from, size_t to, Box *boxes, size_t max);

typedef enum { ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT } TextAlign;

typedef struct {
    float     size;
    float     width; // Breaks lines that are longer. 0: none are
    TextAlign align; // Of its lines to each other
    bool      is_bold;
} TextStyle;

// Text in any size, for layout_paint
Layout *layout_create_styled(Renderer *renderer, const TextStyle *style, const wchar_t *text, size_t length);
Box     layout_ink(const Layout *layout); // What it covers. Letters can reach out of the layout
// Paints it into pixels: red, green, blue and alpha, which is already in the colors. Its left top corner comes to
// (x, y), in pixels. False when the device is lost
bool layout_paint(Renderer *renderer, const Layout *layout, float scale, float x, float y, uint32_t color,
                  uint32_t width_px, uint32_t height_px, uint8_t *pixels);

// An SVG that fills as much of the size as its proportions allow. It cannot have <text>, <style>, masks or filters,
// which Direct2D ignores. nullptr on failure, also if it would take long. Not between surface_begin and surface_end
Image *image_create_svg(Renderer *renderer, const char *svg, size_t length, uint32_t width_px, uint32_t height_px);
void   image_destroy(Image *image);

// The window needs WS_EX_NOREDIRECTIONBITMAP. over_children: what is drawn covers child windows, such as a canvas
Surface *surface_create(Renderer *renderer, HWND window, uint32_t width_px, uint32_t height_px, float dpi,
                        bool over_children);
bool     surface_resize(Surface *surface, uint32_t width_px, uint32_t height_px, float dpi); // As for surface_end
void     surface_destroy(Surface *surface);

void surface_begin(Surface *surface, uint32_t background);
// A filled rectangle with rounded corners
void surface_fill(Surface *surface, Box box, float radius, uint32_t color);
// Its frame, `thickness` wide, inside the same rectangle
void surface_outline(Surface *surface, Box box, float radius, float thickness, uint32_t color);
void surface_layout(Surface *surface, const Layout *layout, float x, float y, uint32_t color);
// In the middle of the box, in its own pixels. It is as opaque as `color`, and with `is_one_color` has that everywhere.
// nullptr draws nothing
void surface_image(Surface *surface, const Image *image, Box box, uint32_t color, bool is_one_color);
// A part of a circle inside the square around it, from the top as a clock goes. `part`: 0 to 1
void surface_arc(Surface *surface, Box box, float part, float thickness, uint32_t color);
// A line through all points, and what is below it down to `bottom`
void surface_curve(Surface *surface, const Point *points, size_t count, float bottom, float thickness, uint32_t line,
                   uint32_t below);
// Between these two, nothing is drawn outside the rectangle
void surface_clip(Surface *surface, Box box);
void surface_unclip(Surface *surface);
bool surface_end(Surface *surface); // False when the device is lost: recreate the renderer
// For tests: red, green, blue and alpha of the frame before the last one
bool surface_read(Surface *surface, uint32_t width_px, uint32_t height_px, uint8_t *pixels);

#ifdef __cplusplus
}
#endif

#endif
