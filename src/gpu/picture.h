// Pixels that the GPU can draw. Whoever draws one holds it until the frame is over. For the main thread
#ifndef LUNETTE_PICTURE_H
#define LUNETTE_PICTURE_H

#include <stddef.h>
#include <stdint.h>

typedef struct App     App;
typedef struct Gpu     Gpu;
typedef struct Picture Picture;

// A part of a text, in the pixels in which it was painted. (0, 0) is where the text begins
typedef struct {
    Picture *picture;
    float    x, y, width, height;
    float    part[4]; // Of the picture, 0 to 1: left, top, right, bottom
} Piece;

typedef struct {
    const Piece *pieces;
    size_t       count;
    float        scale;     // Pixels for each unit
    bool         has_color; // Of its own, as an emoji
} Glyph;

// One user: the caller. Its memory counts for `app`, unless that is nullptr. nullptr: there is not enough
[[nodiscard]] Picture *picture_create(Gpu *gpu, App *app, uint32_t width, uint32_t height, bool smooth);
Picture               *picture_hold(Picture *picture);
void                   picture_release(Picture *picture); // nullptr is fine
uint32_t               picture_width(const Picture *picture);
uint32_t               picture_height(const Picture *picture);
uint64_t               picture_version(const Picture *picture); // Another one after each picture_write
bool                   picture_is_lost(const Picture *picture); // With its device. It draws nothing then

// Memory of the GPU for this part, which must be inside of the picture: red, green, blue and alpha, which has to be in
// the colors already. `pitch` is the distance from row to row in bytes. Fill all of it before anything else of the GPU
// is used, and do not read it. Shown with the next frame. nullptr: there is no memory
uint8_t *picture_write(Picture *picture, uint32_t x, uint32_t y, uint32_t width, uint32_t height, size_t *pitch);

#endif
