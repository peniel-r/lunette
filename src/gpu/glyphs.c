#include "gpu/glyphs.h"
#include "base/wide.h"

#include <math.h>
#include <stdlib.h>

constexpr uint32_t PAGE_SIZE  = 1024;
constexpr int      PAGES_MANY = 4; // Then the next frame begins with none. It would paint again what it needs
constexpr int      PAGES_MAX  = 8;
constexpr size_t   TEXTS_MANY = 20'000;
constexpr float    FONT_MAX   = 512;       // In pixels. Larger text is stretched
constexpr float    PIXELS_MAX = 3'000'000; // Of one text
constexpr float    SIDE_MAX   = 16'000;
constexpr size_t   LENGTH_MAX = 100'000;
constexpr size_t   BUCKETS    = 1024;

typedef struct Entry {
    struct Entry *next;
    uint64_t      hash;
    TextStyle     style;
    float         wanted; // The scale
    uint32_t      color;  // 0: any
    Glyph         glyph;
    Piece        *pieces;
    size_t        length;
    char          text[];
} Entry;

struct Glyphs {
    Gpu     *gpu;
    Picture *pages[PAGES_MAX];
    int      page_count;
    uint32_t x, y, row; // Where there is room on the last page, and how high its last row is
    size_t   text_count;
    Entry   *buckets[BUCKETS];
};

Glyphs *glyphs_create(Gpu *gpu) {
    Glyphs *glyphs = calloc(1, sizeof(*glyphs));
    if (glyphs != nullptr) {
        glyphs->gpu = gpu;
    }
    return glyphs;
}

static void forget(Glyphs *glyphs) {
    for (size_t i = 0; i < BUCKETS; i++) {
        while (glyphs->buckets[i] != nullptr) {
            Entry *entry       = glyphs->buckets[i];
            glyphs->buckets[i] = entry->next;
            free(entry->pieces);
            free(entry);
        }
    }
    for (int i = 0; i < glyphs->page_count; i++) {
        picture_release(glyphs->pages[i]); // Frames that show it have it still
    }
    glyphs->page_count = 0;
    glyphs->text_count = 0;
}

void glyphs_destroy(Glyphs *glyphs) {
    if (glyphs != nullptr) {
        forget(glyphs);
        free(glyphs);
    }
}

void glyphs_begin(Glyphs *glyphs) {
    if (glyphs->page_count >= PAGES_MANY || glyphs->text_count >= TEXTS_MANY) {
        forget(glyphs);
    }
}

// ---- Finding them

static uint64_t hash_of(Text text) {
    uint64_t hash = 14695981039346656037u; // FNV-1a
    for (size_t i = 0; i < text.length; i++) {
        hash = (hash ^ (uint8_t)text.data[i]) * 1099511628211u;
    }
    return hash;
}

static Entry *look(const Glyphs *glyphs, uint64_t hash, Text text, const TextStyle *style, float scale,
                   uint32_t color) {
    Entry *entry = glyphs->buckets[hash % BUCKETS];
    while (entry != nullptr &&
           (entry->hash != hash || entry->length != text.length || entry->wanted != scale || entry->color != color ||
            entry->style.size != style->size || entry->style.width != style->width ||
            entry->style.align != style->align || entry->style.is_bold != style->is_bold ||
            memcmp(entry->text, text.data, text.length) != 0)) {
        entry = entry->next;
    }
    return entry;
}

static Entry *add(Glyphs *glyphs, uint64_t hash, Text text, const TextStyle *style, float scale, uint32_t color) {
    Entry *entry = calloc(1, sizeof(*entry) + text.length + 1);
    if (entry != nullptr) {
        entry->hash   = hash;
        entry->style  = *style;
        entry->wanted = scale;
        entry->color  = color;
        entry->length = text.length;
        memcpy(entry->text, text.data, text.length);
        entry->next                     = glyphs->buckets[hash % BUCKETS];
        glyphs->buckets[hash % BUCKETS] = entry;
        glyphs->text_count++;
    }
    return entry;
}

// ---- Painting them

typedef struct {
    float    scale;
    float    shift;     // How far the text begins to the right of its left edge, because of its align
    int      left, top; // Of the pixels, from where the text begins
    uint32_t width, height;
    uint8_t *pixels;
} Sheet;

static bool needs_colors(const Sheet *sheet) {
    for (size_t i = 0; i < (size_t)sheet->width * sheet->height; i++) {
        const uint8_t *p = sheet->pixels + 4 * i;
        if (p[0] != p[3] || p[1] != p[3] || p[2] != p[3]) {
            return true;
        }
    }
    return false;
}

static bool find_room(Glyphs *glyphs, uint32_t width, uint32_t height, const char **reason) {
    if (glyphs->page_count > 0 && glyphs->x + width > PAGE_SIZE) {
        glyphs->x = 0;
        glyphs->y += glyphs->row;
        glyphs->row = 0;
    }
    if (glyphs->page_count == 0 || glyphs->y + height > PAGE_SIZE) {
        if (glyphs->page_count == PAGES_MAX) {
            *reason = "there are too many different texts in this frame";
            return false;
        }
        Picture *page = picture_create(glyphs->gpu, nullptr, PAGE_SIZE, PAGE_SIZE, true);
        if (page == nullptr) {
            *reason = "no memory for more texts";
            return false;
        }
        glyphs->pages[glyphs->page_count++] = page;
        glyphs->x = glyphs->y = glyphs->row = 0;
    }
    glyphs->row = height > glyphs->row ? height : glyphs->row;
    return true;
}

// With one more pixel on each side, because the GPU mixes neighbours
static bool copy_piece(Glyphs *glyphs, const Sheet *sheet, uint32_t x, uint32_t y, uint32_t width, uint32_t height,
                       Piece *piece, const char **reason) {
    if (!find_room(glyphs, width + 2, height + 2, reason)) {
        return false;
    }
    Picture *page = glyphs->pages[glyphs->page_count - 1];
    size_t   pitch;
    uint8_t *to = picture_write(page, glyphs->x, glyphs->y, width + 2, height + 2, &pitch);
    if (to == nullptr) {
        *reason = "no memory for more texts";
        return false;
    }
    for (uint32_t row = 0; row < height + 2; row++, to += pitch) {
        int64_t from_y = (int64_t)y + row - 1, from_x = (int64_t)x - 1;
        if (from_y < 0 || from_y >= sheet->height) {
            memset(to, 0, ((size_t)width + 2) * 4);
            continue;
        }
        const uint8_t *from  = sheet->pixels + (size_t)from_y * sheet->width * 4;
        uint32_t       first = from_x < 0 ? 1 : 0, last = from_x + width + 2 > sheet->width ? 1 : 0;
        memset(to, 0, (size_t)first * 4);
        memcpy(to + (size_t)first * 4, from + (size_t)(from_x + first) * 4, ((size_t)width + 2 - first - last) * 4);
        memset(to + ((size_t)width + 2 - last) * 4, 0, (size_t)last * 4);
    }
    float left = (float)glyphs->x + 1, top = (float)glyphs->y + 1;
    *piece = (Piece){ .picture = page,
                      .x       = (float)(sheet->left + (int)x),
                      .y       = (float)(sheet->top + (int)y),
                      .width   = (float)width,
                      .height  = (float)height,
                      .part    = { left / PAGE_SIZE, top / PAGE_SIZE, (left + (float)width) / PAGE_SIZE,
                                   (top + (float)height) / PAGE_SIZE } };
    glyphs->x += width + 2;
    return true;
}

static bool copy_sheet(Glyphs *glyphs, const Sheet *sheet, Entry *entry, const char **reason) {
    constexpr uint32_t MOST  = PAGE_SIZE - 2;
    uint32_t           count = ((sheet->width + MOST - 1) / MOST) * ((sheet->height + MOST - 1) / MOST);
    entry->pieces            = calloc(count + 1, sizeof(*entry->pieces));
    if (entry->pieces == nullptr) {
        *reason = "no memory for more texts";
        return false;
    }
    for (uint32_t y = 0; y < sheet->height; y += MOST) {
        for (uint32_t x = 0; x < sheet->width; x += MOST) {
            uint32_t width  = sheet->width - x < MOST ? sheet->width - x : MOST;
            uint32_t height = sheet->height - y < MOST ? sheet->height - y : MOST;
            if (!copy_piece(glyphs, sheet, x, y, width, height, &entry->pieces[entry->glyph.count], reason)) {
                return false;
            }
            entry->glyph.count++;
        }
    }
    entry->glyph.pieces = entry->pieces;
    return true;
}

// Where the pixels are, and at which scale. False if there is nothing to see
static bool measure(const Layout *layout, const TextStyle *style, float scale, Sheet *sheet) {
    Box   ink    = layout_ink(layout);
    float middle = style->width > 0 ? style->width : layout_width(layout);
    float shift  = style->align == ALIGN_CENTER ? middle / 2 : style->align == ALIGN_RIGHT ? middle : 0;
    if (!(ink.width > 0 && ink.height > 0)) {
        return false;
    }
    scale      = fminf(scale, FONT_MAX / style->size);
    scale      = fminf(scale, SIDE_MAX / fmaxf(ink.width, ink.height));
    scale      = fminf(scale, sqrtf(PIXELS_MAX / ink.width / ink.height));
    float left = floorf((ink.x - shift) * scale) - 1, top = floorf(ink.y * scale) - 1;
    *sheet = (Sheet){ .scale  = scale,
                      .shift  = shift,
                      .left   = (int)left,
                      .top    = (int)top,
                      .width  = (uint32_t)(ceilf((ink.x + ink.width - shift) * scale) + 1 - left),
                      .height = (uint32_t)(ceilf((ink.y + ink.height) * scale) + 1 - top) };
    return true;
}

static bool paint(Glyphs *glyphs, Renderer *renderer, Arena *arena, Entry *entry, const char **reason) {
    constexpr uint32_t WHITE = 0xFFFFFFFF;
    size_t             mark  = arena->used;
    WideText           wide  = wide_from_any(arena, (Text){ entry->text, entry->length });
    Layout            *layout =
        wide.data != nullptr ? layout_create_styled(renderer, &entry->style, wide.data, wide.length) : nullptr;
    Sheet sheet = {};
    arena_reset(arena, mark);
    if (layout == nullptr) {
        *reason = "no memory for this text";
        return false;
    }
    entry->glyph.scale = entry->wanted;
    if (!measure(layout, &entry->style, entry->wanted, &sheet)) {
        layout_destroy(layout);
        return true;
    }
    sheet.pixels = malloc((size_t)sheet.width * sheet.height * 4);
    bool ok =
        sheet.pixels != nullptr &&
        layout_paint(renderer, layout, sheet.scale, -sheet.shift * sheet.scale - (float)sheet.left, -(float)sheet.top,
                     entry->color != 0 ? entry->color : WHITE, sheet.width, sheet.height, sheet.pixels);
    entry->glyph.scale     = sheet.scale;
    entry->glyph.has_color = ok && (entry->color != 0 || needs_colors(&sheet));
    *reason                = "this text cannot be painted";
    ok = ok && ((entry->glyph.has_color && entry->color == 0) || copy_sheet(glyphs, &sheet, entry, reason));
    free(sheet.pixels);
    layout_destroy(layout);
    return ok;
}

static void drop_newest(Glyphs *glyphs, const Entry *entry) {
    Entry **bucket = &glyphs->buckets[entry->hash % BUCKETS];
    Entry  *newest = *bucket;
    *bucket        = newest->next;
    glyphs->text_count--;
    free(newest->pieces);
    free(newest);
}

bool glyphs_find(Glyphs *glyphs, Renderer *renderer, Arena *arena, Text text, const TextStyle *style, float scale,
                 uint32_t color, Glyph *glyph, const char **reason) {
    uint64_t hash = hash_of(text);
    if (text.length > LENGTH_MAX) {
        *reason = "a text has at most 100,000 bytes";
        return false;
    }
    // Painted white, the GPU can give it any color. Only if it has some of its own, it is painted once for each
    for (int i = 0; i < 2; i++) {
        uint32_t key   = i == 0 ? 0 : color;
        Entry   *entry = look(glyphs, hash, text, style, scale, key);
        if (entry == nullptr) {
            entry = add(glyphs, hash, text, style, scale, key);
            if (entry == nullptr) {
                *reason = "no memory for more texts";
                return false;
            }
            if (!paint(glyphs, renderer, arena, entry, reason)) {
                drop_newest(glyphs, entry);
                return false;
            }
        }
        *glyph = entry->glyph;
        if (!glyph->has_color || color >> 24 == 0) {
            break;
        }
    }
    return true;
}
