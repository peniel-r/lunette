// Where boxes in each other go: rows, columns, and texts that wrap. arrange.c is the only file that knows Clay
// (https://github.com/nicbarker/clay). All of it is for the main thread.
#ifndef LUNETTE_ARRANGE_H
#define LUNETTE_ARRANGE_H

#include "base/arena.h"
#include "base/text.h"
#include "kernel/app.h"

constexpr int    ARRANGE_BOXES_MAX = 2'000;
constexpr double ARRANGE_SIZE_MAX  = 1e6;

typedef enum : uint8_t {
    SIZE_FIT,  // As large as what is in it
    SIZE_GROW, // Takes what the others leave
    SIZE_FIXED
} SizeKind;

typedef struct {
    SizeKind kind;
    double   size, min, max; // max: 0 for none
} SizeRule;

typedef enum : uint8_t { AT_START, AT_MIDDLE, AT_LAST } Alignment;

typedef struct {
    int       parent;  // Its number, which is lower. -1 for the first one. What is in a box follows it directly
    bool      is_row;  // Otherwise a column
    bool      scrolls; // Its content can be higher than itself. Its own size does not follow from that
    Alignment align, valign;
    SizeRule  width, height;
    double    padding, gap; // Rounded to whole units
    Text      text;         // Only in a box without others. Breaks at spaces and line breaks. No data: none
    double    size;         // Of the text
    bool      is_bold;

    // What comes out, as if nothing was scrolled
    double x, y, box_width, box_height;
    double content_height; // Of what scrolls, at least the height of the box
} ArrangedBox;

typedef struct {
    int    box;
    Text   text; // In the arena
    double x, y, width;
} ArrangedLine;

typedef struct {
    ArrangedBox  *boxes;
    int           count;
    double        width, height; // What there is for the first box
    ArrangedLine *lines;         // Of all texts, without the empty ones. In the arena
    int           line_count;
} Arrangement;

// False without memory
typedef bool (*MeasureText)(void *user, Text text, double size, bool is_bold, double result[static 2]);

typedef struct Arranger Arranger;

Arranger *arranger_create(App *app); // nullptr without memory, about 9 MB, which count for the app
void      arranger_destroy(Arranger *arranger);
// Texts are measured once and remembered, until some frames did not have them
void arranger_begin_frame(Arranger *arranger);
// False with a reason, and with the number of the box that it is about, or -1. Ends soon, whatever the boxes say
bool arranger_run(Arranger *arranger, Arrangement *arrangement, MeasureText measure, void *user, Arena *arena,
                  const char **reason, int *wrong);

#endif
