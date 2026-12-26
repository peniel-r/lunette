// Texts as pictures. Each one is painted once and then drawn from there, until there are too many
#ifndef LUNETTE_GLYPHS_H
#define LUNETTE_GLYPHS_H

#include "base/arena.h"
#include "base/text.h"
#include "gpu/picture.h"
#include "render/render.h"

typedef struct Glyphs Glyphs;

Glyphs *glyphs_create(Gpu *gpu); // nullptr without memory
void    glyphs_destroy(Glyphs *glyphs);
void    glyphs_begin(Glyphs *glyphs); // A new frame begins. Then it is time to forget texts

// `scale` is how many pixels a unit has where it is drawn. The arena is used only during the call. False with a reason
bool glyphs_find(Glyphs *glyphs, Renderer *renderer, Arena *arena, Text text, const TextStyle *style, float scale,
                 uint32_t color, Glyph *glyph, const char **reason);

#endif
