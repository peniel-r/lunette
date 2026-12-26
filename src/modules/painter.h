// What the functions of a painter share. They are described in gpu.c
#ifndef LUNETTE_PAINTER_H
#define LUNETTE_PAINTER_H

#include "gpu/draw.h"
#include "kernel/module.h"
#include "ui/ui.h"

extern const char BOX_FIELDS[]; // Of the record `Box`

CallStatus painter_layout(Call *call);
// Below y. False with a reason
bool painter_write(Ui *ui, Draw *draw, Text text, const TextStyle *style, double x, double y, uint32_t color,
                   const char **reason);

#endif
