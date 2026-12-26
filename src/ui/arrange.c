#include "ui/arrange.h"

#include <clay_double.h>
#include <math.h>
#include <string.h>

constexpr int      ELEMENTS_MAX   = 8'192; // Of Clay, for boxes and lines of texts
constexpr int      LINES_MAX      = 8'192;
constexpr int      LINE_BYTES_MAX = 10'000;
constexpr int      FONTS          = 16;
constexpr double   GAP_MAX        = 10'000;
constexpr double   SIZE_STEPS     = 32; // Clay has whole numbers for the sizes of texts
constexpr double   ENDLESS        = 1e9;
static const char *NO_MEMORY      = "no memory for this layout";
static const char *TOO_MANY       = "a layout has at most 2,000 boxes and 8,000 lines";

// One line of a text before it wraps
typedef struct {
    Text text;
    int  box;
} Line;

typedef struct {
    double size, space, height;
    bool   is_bold;
} Font;

struct Arranger {
    App          *app;
    size_t        size; // Of this block, with the memory of Clay behind it
    Clay_Context *clay;
    uint32_t      frame;
    Font          fonts[FONTS];
    int           next_font;
    ArrangedLine  result[LINES_MAX];
    Line          lines[LINES_MAX];
    // During arranger_run
    MeasureText measure;
    void       *user;
    bool        has_failed, is_full; // is_full: no place to remember more texts
};

// ---- Texts

static Font *find_font(Arranger *arranger, double size, bool is_bold) {
    double space[2] = {};
    for (int i = 0; i < FONTS; i++) {
        Font *font = &arranger->fonts[i];
        if (font->size == size && font->is_bold == is_bold) {
            return font;
        }
    }
    Font *font = &arranger->fonts[arranger->next_font];
    if (!arranger->measure(arranger->user, text_of(" "), size, is_bold, space)) {
        arranger->has_failed = true;
        size                 = 0; // It is not kept
    }
    arranger->next_font = (arranger->next_font + 1) % FONTS;
    *font               = (Font){ size, space[0], space[1], is_bold };
    return font;
}

static Clay_Dimensions measure_word(Clay_StringSlice word, Clay_TextElementConfig *config, void *user) {
    Arranger   *arranger = user;
    double      size     = config->fontSize / SIZE_STEPS;
    const Font *font     = find_font(arranger, size, config->fontId != 0);
    double      result[] = { 0, font->height };
    if (word.length == 1 && word.chars[0] == ' ') {
        result[0] = font->space;
    } else if (word.length > 0 && !arranger->has_failed &&
               !arranger->measure(user == nullptr ? nullptr : arranger->user, (Text){ word.chars, (size_t)word.length },
                                  size, config->fontId != 0, result)) {
        arranger->has_failed = true;
    }
    if (!(result[0] >= 0 && result[0] <= ENDLESS && result[1] >= 0 && result[1] <= ENDLESS)) {
        arranger->has_failed = true;
    }
    return arranger->has_failed ? (Clay_Dimensions){} : (Clay_Dimensions){ result[0], result[1] };
}

static void handle_error(Clay_ErrorData error) {
    Arranger *arranger = error.userData;
    switch (error.errorType) {
        case CLAY_ERROR_TYPE_DUPLICATE_ID: // Its ids are only 32 bits of a hash. We do not use them
            break;
        case CLAY_ERROR_TYPE_ELEMENTS_CAPACITY_EXCEEDED:
        case CLAY_ERROR_TYPE_TEXT_MEASUREMENT_CAPACITY_EXCEEDED:
            arranger->is_full = true;
            break;
        default:
            arranger->has_failed = true;
            break;
    }
}

// Clay finds texts by 32 bits of a hash. If two have the same, it takes the words of one for the other and reads beside
// it. So all are in one block, with room for the longest one behind them. Lines are separate texts, because Clay reads
// the byte before one that begins with a line break
static int copy_lines(Arranger *arranger, const Arrangement *all, Arena *arena, const char **reason, int *wrong) {
    size_t size  = 0;
    int    count = 0;
    for (int i = 0; i < all->count; i++) {
        size += all->boxes[i].text.length;
    }
    char *to = arena_push(arena, size + LINE_BYTES_MAX + 2, 1);
    if (to == nullptr) {
        *reason = NO_MEMORY;
        return -1;
    }
    to++;
    for (int i = 0; i < all->count; i++) {
        Text rest = all->boxes[i].text;
        for (bool has_more = rest.data != nullptr; has_more;) {
            const char *end  = rest.length > 0 ? memchr(rest.data, '\n', rest.length) : nullptr;
            Text        line = { rest.data, end != nullptr ? (size_t)(end - rest.data) : rest.length };
            has_more         = end != nullptr;
            rest             = has_more ? (Text){ end + 1, rest.length - line.length - 1 } : rest;
            line.length -= has_more && line.length > 0 && line.data[line.length - 1] == '\r';
            if (count == LINES_MAX) {
                *reason = TOO_MANY;
                return -1;
            }
            if (line.length > LINE_BYTES_MAX) {
                *reason = "a line of a text in a layout has at most 10,000 bytes";
                *wrong  = i;
                return -1;
            }
            if (line.length > 0) {
                memcpy(to, line.data, line.length);
            }
            arranger->lines[count++] = (Line){ { to, line.length }, i };
            to += line.length;
        }
    }
    return count;
}

// ---- Boxes

static bool is_size(double value) {
    return value >= 0 && value <= ARRANGE_SIZE_MAX;
}

static bool is_rule(const SizeRule *rule) {
    return is_size(rule->min) && is_size(rule->max) && (rule->kind != SIZE_FIXED || is_size(rule->size));
}

static bool check(const Arrangement *all, const char **reason, int *wrong) {
    if (all->count < 1 || all->count > ARRANGE_BOXES_MAX) {
        *reason = TOO_MANY;
        return false;
    }
    if (!is_size(all->width) || !is_size(all->height)) {
        *reason = "the size of a layout must be between 0 and 1,000,000";
        return false;
    }
    for (int i = 0; i < all->count && *reason == nullptr; i++) {
        const ArrangedBox *box = &all->boxes[i];
        *wrong                 = i;
        if (!is_rule(&box->width) || !is_rule(&box->height)) {
            *reason = "sizes must be between 0 and 1,000,000";
        } else if (!(box->padding >= 0 && box->padding <= GAP_MAX && box->gap >= 0 && box->gap <= GAP_MAX)) {
            *reason = "padding and gap must be between 0 and 10,000";
        } else if (box->text.data != nullptr && !(box->size >= 1 && box->size <= 1000)) {
            *reason = "the size of a text must be between 1 and 1,000";
        } else if (box->scrolls && (box->width.kind == SIZE_FIT || box->height.kind == SIZE_FIT)) {
            *reason = "a box that scrolls cannot be as large as its content. It needs sizes, or 'grow'";
        }
    }
    *wrong = *reason == nullptr ? -1 : *wrong;
    return *reason == nullptr;
}

static Clay_SizingAxis sizing_of(const SizeRule *rule, bool is_height) {
    double max  = rule->max > 0 ? rule->max : ENDLESS;
    double size = fmin(fmax(rule->size, rule->min), max);
    // Heights are never squeezed, as texts would lose lines. For Clay, only "fixed" ones cannot be
    return rule->kind == SIZE_FIXED ? (Clay_SizingAxis){ { .minMax = { size, size } }, CLAY__SIZING_TYPE_FIXED }
                                    : (Clay_SizingAxis){ { .minMax = { rule->min, max } },
                                                         rule->kind == SIZE_GROW ? CLAY__SIZING_TYPE_GROW
                                                         : is_height             ? CLAY__SIZING_TYPE_FIXED
                                                                                 : CLAY__SIZING_TYPE_FIT };
}

static void add_line(Arranger *arranger, const Line *line, const ArrangedBox *box, int number, bool is_only) {
    static const Clay_TextAlignment ALIGNS[] = { CLAY_TEXT_ALIGN_LEFT, CLAY_TEXT_ALIGN_CENTER, CLAY_TEXT_ALIGN_RIGHT };
    Clay_TextElementConfig          config   = { .userData      = (void *)((uintptr_t)number + 1),
                                                 .fontId        = box->is_bold,
                                                 .fontSize      = (uint16_t)lround(box->size * SIZE_STEPS),
                                                 .textAlignment = ALIGNS[box->align] };
    Clay_String                     text     = { .length = (int32_t)line->text.length, .chars = line->text.data };
    double                          height   = 0;
    if (text.length == 0) { // It is as high as others. Clay measures a lone space as no height, so it gets its font's
        text    = (Clay_String){ .length = 1, .chars = " " };
        height  = find_font(arranger, config.fontSize / SIZE_STEPS, box->is_bold)->height;
        is_only = false;
    }
    if (!is_only) { // Otherwise the lines would lie on each other in a box that is not high enough
        SizeRule fit = {}, high = { .min = height };
        Clay__OpenElement();
        Clay__ConfigureOpenElement(
            (Clay_ElementDeclaration){ .layout = { .sizing = { sizing_of(&fit, false), sizing_of(&high, true) } } });
    }
    Clay__OpenTextElement(text, config);
    if (!is_only) {
        Clay__CloseElement();
    }
}

static void open_box(const ArrangedBox *box, int number, const Clay_Sizing *sizing, bool is_empty) {
    static const Clay_LayoutAlignmentX X[]     = { CLAY_ALIGN_X_LEFT, CLAY_ALIGN_X_CENTER, CLAY_ALIGN_X_RIGHT };
    static const Clay_LayoutAlignmentY Y[]     = { CLAY_ALIGN_Y_TOP, CLAY_ALIGN_Y_CENTER, CLAY_ALIGN_Y_BOTTOM };
    uint16_t                           padding = is_empty ? 0 : (uint16_t)lround(box->padding);
    Clay__OpenElement();
    Clay__ConfigureOpenElement((Clay_ElementDeclaration){
        .layout = { .sizing         = *sizing,
                    .padding        = { padding, padding, padding, padding },
                    .childGap       = (uint16_t)lround(box->gap),
                    .childAlignment = { X[box->align], Y[box->valign] },
                    .layoutDirection =
                        box->is_row && box->text.data == nullptr ? CLAY_LEFT_TO_RIGHT : CLAY_TOP_TO_BOTTOM },
        .custom = { .customData = (void *)((uintptr_t)number + 1) } });
}

typedef struct {
    Arrangement *all;
    int          line_count; // In arranger->lines
    int          first;      // The outermost box
    bool         is_content; // Only what is in it, as high as it wants to be
} Tree;

static void add_text(Arranger *arranger, const Tree *tree, int box, int *line) {
    int from = *line;
    while (*line < tree->line_count && arranger->lines[*line].box == box) {
        ++*line;
    }
    for (int i = from; i < *line; i++) {
        add_line(arranger, &arranger->lines[i], &tree->all->boxes[box], i, *line - from == 1);
    }
}

// What is in a box that scrolls is left out: that is a tree of its own
static void add_boxes(Arranger *arranger, const Tree *tree) {
    ArrangedBox *boxes = tree->all->boxes;
    int          line = 0, open = tree->first;
    int          left_out = -1; // What scrolls
    for (int i = tree->first; i < tree->all->count; i++) {
        const ArrangedBox *box    = &boxes[i];
        bool               is_out = box->parent < tree->first;
        if (i > tree->first && is_out) {
            break;
        }
        while (line < tree->line_count && arranger->lines[line].box < i) {
            line++;
        }
        if (left_out >= 0 && box->parent >= left_out) {
            continue; // Numbers grow from the outside to the inside, so that is somewhere in it
        }
        left_out = -1;
        for (; i > tree->first && open != box->parent; open = boxes[open].parent) {
            Clay__CloseElement();
        }
        bool        is_content = i == tree->first && tree->is_content;
        Clay_Sizing sizing     = { sizing_of(&box->width, false), sizing_of(&box->height, true) };
        if (is_content) {
            SizeRule width  = { .kind = SIZE_FIXED, .size = box->box_width };
            SizeRule height = { .kind = SIZE_FIT, .min = box->box_height };
            sizing          = (Clay_Sizing){ sizing_of(&width, false), sizing_of(&height, true) };
        }
        open     = i;
        left_out = box->scrolls && !is_content ? i : -1;
        open_box(box, i, &sizing, left_out >= 0);
        if (left_out < 0) {
            add_text(arranger, tree, i, &line);
        }
    }
    for (; open != tree->first; open = boxes[open].parent) {
        Clay__CloseElement();
    }
    Clay__CloseElement();
}

static bool take_line(Arranger *arranger, Arrangement *all, const Clay_RenderCommand *command, double x, double y) {
    const Line      *line = &arranger->lines[(uintptr_t)command->userData - 1];
    Clay_StringSlice text = command->renderData.text.stringContents;
    ptrdiff_t        from = text.chars - line->text.data, length = text.length;
    if (from < 0 || from > (ptrdiff_t)line->text.length) { // Also the space for an empty line
        return true;
    }
    ptrdiff_t left = (ptrdiff_t)line->text.length - from;
    length         = length < left ? length : left;
    while (length > 0 && text.chars[length - 1] == ' ') {
        length--;
    }
    if (length <= 0) {
        return true;
    }
    if (all->line_count == LINES_MAX) {
        return false;
    }
    all->lines[all->line_count++] = (ArrangedLine){ line->box,
                                                    { text.chars, (size_t)length },
                                                    x + command->boundingBox.x,
                                                    y + command->boundingBox.y,
                                                    command->boundingBox.width };
    return true;
}

static bool take_places(Arranger *arranger, const Tree *tree, const Clay_RenderCommandArray *commands) {
    ArrangedBox *boxes = tree->all->boxes, *first = &boxes[tree->first];
    double       x = tree->is_content ? first->x : 0, y = tree->is_content ? first->y : 0;
    for (int32_t i = 0; i < commands->length; i++) {
        const Clay_RenderCommand *command = &commands->internalArray[i];
        Clay_BoundingBox          at      = command->boundingBox;
        if (command->commandType == CLAY_RENDER_COMMAND_TYPE_TEXT) {
            if (!take_line(arranger, tree->all, command, x, y)) {
                return false;
            }
        } else if (command->commandType == CLAY_RENDER_COMMAND_TYPE_CUSTOM) {
            ArrangedBox *box = &boxes[(uintptr_t)command->renderData.custom.customData - 1];
            if (box == first && tree->is_content) {
                box->content_height = at.height;
                continue;
            }
            box->x              = x + at.x;
            box->y              = y + at.y;
            box->box_width      = at.width;
            box->box_height     = at.height;
            box->content_height = at.height;
        }
    }
    return true;
}

// Clay remembers elements from one layout to the next, which would mix up trees that are laid out in the same frame
static void forget_elements(Clay_Context *clay) {
    clay->layoutElementsHashMapInternal.length = 0;
    clay->layoutElementsHashMapFreeList.length = 0;
    clay->scrollContainerDatas.length          = 0;
    clay->transitionDatas.length               = 0;
    memset(clay->layoutElementsHashMap.internalArray, 0xFF,
           (size_t)clay->layoutElementsHashMap.capacity * sizeof(int32_t));
}

static bool arrange(Arranger *arranger, const Tree *tree, const char **reason) {
    const ArrangedBox *first = &tree->all->boxes[tree->first];
    Clay_Context      *clay  = arranger->clay;
    int                old   = tree->all->line_count;
    for (int i = 0; i < 2; i++) { // Again with nothing remembered if there was no place for more
        arranger->is_full     = false;
        tree->all->line_count = old;
        forget_elements(clay);
        clay->generation = arranger->frame - 1; // One for the frame, not for each tree
        Clay_SetLayoutDimensions(tree->is_content ? (Clay_Dimensions){ first->box_width, ENDLESS }
                                                  : (Clay_Dimensions){ tree->all->width, tree->all->height });
        Clay_BeginLayout();
        add_boxes(arranger, tree);
        Clay_RenderCommandArray commands = Clay_EndLayout(0); // The time is for transitions, which we have none of
        bool too_many = clay->booleanWarnings.maxElementsExceeded || clay->booleanWarnings.maxRenderCommandsExceeded ||
                        clay->wrappedTextLines.length >= clay->wrappedTextLines.capacity - 1;
        if (too_many || arranger->has_failed) {
            *reason =
                arranger->has_failed ? "there is no memory for a text of this layout, or it has no size" : TOO_MANY;
            return false;
        }
        if (!arranger->is_full) {
            *reason = take_places(arranger, tree, &commands) ? nullptr : TOO_MANY;
            return *reason == nullptr;
        }
        Clay_ResetMeasureTextCache();
    }
    *reason = TOO_MANY;
    return false;
}

bool arranger_run(Arranger *arranger, Arrangement *arrangement, MeasureText measure, void *user, Arena *arena,
                  const char **reason, int *wrong) {
    *reason = nullptr;
    *wrong  = -1;
    if (!check(arrangement, reason, wrong)) {
        return false;
    }
    Tree tree               = { .all = arrangement };
    arranger->measure       = measure;
    arranger->user          = user;
    arranger->has_failed    = false;
    arrangement->lines      = arranger->result;
    arrangement->line_count = 0;
    tree.line_count         = copy_lines(arranger, arrangement, arena, reason, wrong);
    if (tree.line_count < 0) {
        return false;
    }
    Clay_SetCurrentContext(arranger->clay);
    Clay_SetMeasureTextFunction(measure_word, arranger);
    bool ok = arrange(arranger, &tree, reason);
    for (int i = 0; i < arrangement->count && ok; i++) { // One that is in another one comes later, and is known then
        if (arrangement->boxes[i].scrolls) {
            tree.first      = i;
            tree.is_content = true;
            ok              = arrange(arranger, &tree, reason);
        }
    }
    if (arranger->has_failed) { // Sizes that were not measured are remembered as nothing
        Clay_ResetMeasureTextCache();
        memset(arranger->fonts, 0, sizeof(arranger->fonts));
    }
    return ok;
}

// ---- Life

void arranger_begin_frame(Arranger *arranger) {
    arranger->frame++;
}

Arranger *arranger_create(App *app) {
    Clay_SetCurrentContext(nullptr); // Otherwise the next ones are about the last one
    Clay_SetMaxElementCount(ELEMENTS_MAX);
    size_t    clay     = Clay_MinMemorySize();
    size_t    size     = sizeof(Arranger) + clay;
    Arranger *arranger = app_allocate(app, size);
    if (arranger == nullptr) {
        return nullptr;
    }
    arranger->app  = app;
    arranger->size = size;
    arranger->clay = Clay_Initialize(Clay_CreateArenaWithCapacityAndMemory(clay, arranger + 1), (Clay_Dimensions){},
                                     (Clay_ErrorHandler){ handle_error, arranger });
    if (arranger->clay == nullptr || arranger->has_failed) {
        arranger_destroy(arranger);
        return nullptr;
    }
    Clay_SetCullingEnabled(false);
    return arranger;
}

void arranger_destroy(Arranger *arranger) {
    if (arranger != nullptr) {
        Clay_SetCurrentContext(nullptr);
        app_free(arranger->app, arranger, arranger->size);
    }
}
