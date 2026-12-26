// Records what one frame of a canvas shows: corners, triangles and batches that gpu.c gives to the GPU as they are.
// It knows no GPU. All of it is for the main thread.
//
// Sizes are units of the canvas, colors 0xAARRGGBB. A function that returns false has recorded nothing, and `reason`
// says which mistake it was.
#ifndef LUNETTE_DRAW_H
#define LUNETTE_DRAW_H

#include "gpu/picture.h"
#include "kernel/handle.h"

typedef struct Draw Draw;

// What scripts draw with: a Draw for the time of one frame. Its functions are in modules/gpu.c
extern const ObjectType PAINTER_TYPE;

constexpr int DRAW_DEPTH_MAX  = 64;
constexpr int DRAW_VERTEX_MAX = 1'000'000; // In one frame

// As canvas.hlsl reads it
typedef struct {
    float   position[2]; // In pixels
    float   place[2];    // In units, from the middle of the shape
    float   half[2];     // Half of its size. Below 0: a polygon, and place[0] is how much of the pixel it covers
    float   radius, line;
    float   part[2]; // 0 to 1, from the left top to the right bottom of the shape
    uint8_t color[4];
} Vertex;

typedef struct {
    int32_t left, top, right, bottom;
} PixelBox;

typedef struct {
    PixelBox clip;
    Picture *picture;      // Held until the frame after the next. nullptr for shapes
    uint64_t version;      // Of the picture. 0 for texts, whose places never get another one
    uint32_t first, count; // Indices
} Batch;

typedef struct {
    float           width, height, scale; // `scale`: pixels for each unit
    uint32_t        width_px, height_px, background;
    const Vertex   *vertices;
    const uint32_t *indices;
    const Batch    *batches;
    size_t          vertex_count, index_count, batch_count;
} Frame;

Draw *draw_create(App *app); // nullptr without memory, which counts for the app
void  draw_destroy(Draw *draw);

void  draw_begin(Draw *draw, float width, float height, float scale, uint32_t background);
Frame draw_frame(const Draw *draw);   // Valid until something else is recorded
bool  draw_is_same(const Draw *draw); // As the frame before

bool draw_push(Draw *draw, const char **reason); // Remembers the place, alpha and the clip
bool draw_pop(Draw *draw, const char **reason);
bool draw_move(Draw *draw, double x, double y, const char **reason);
bool draw_rotate(Draw *draw, double radians, const char **reason);
bool draw_scale(Draw *draw, double x, double y, const char **reason);
bool draw_alpha(Draw *draw, double alpha, const char **reason); // Multiplies the one that there is
// x, y, width, height. Nothing outside is drawn until the pop. A rotated one is not possible
bool draw_clip(Draw *draw, const double box[static 4], const char **reason);

// `line` 0 fills the shape. Otherwise it is the thickness of its edge, which is inside of the shape
bool draw_rect(Draw *draw, const double box[static 4], double radius, double line, uint32_t color, const char **reason);
bool draw_circle(Draw *draw, double x, double y, double radius, double line, uint32_t color, const char **reason);
bool draw_line(Draw *draw, const double ends[static 4], double width, uint32_t color, const char **reason);
// How many pixels a unit has here, in the larger direction
float draw_scale_of(const Draw *draw);
// One that was found for draw_scale_of. A color of its own stays
bool draw_text(Draw *draw, const Glyph *glyph, double x, double y, uint32_t color, const char **reason);
// `from`: the part of it, in its pixels. The color multiplies with its own ones, so white leaves them
bool draw_picture(Draw *draw, Picture *picture, const double from[static 4], const double box[static 4], uint32_t color,
                  const char **reason);
// x and y of each point. At most POLYGON_MAX
bool draw_polygon(Draw *draw, const double *points, size_t count, uint32_t color, const char **reason);

#endif
