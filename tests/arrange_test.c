// Where boxes go. The font of these tests has letters half as wide as high, and lines 1.25 times as high
#include "kernel/app.h"
#include "test.h"
#include "ui/arrange.h"

#include <math.h>
#include <stdlib.h>

static const Package PACKAGE = { .name = "arrange-test" };

static App       g_app;
static Arena     g_arena;
static Arranger *g_arranger;
static int       g_measured; // How many texts
static bool      g_measure_fails;
static double    g_factor = 1;

static bool measure(void *, Text text, double size, bool is_bold, double result[static 2]) {
    g_measured++;
    result[0] = (double)text.length * size / 2 * (is_bold ? 2 : 1) * g_factor;
    result[1] = size * 1.25;
    return !g_measure_fails;
}

static const char *g_reason;
static int         g_wrong;

static bool run(Arrangement *all) {
    g_reason = nullptr;
    g_wrong  = -1;
    arranger_begin_frame(g_arranger);
    return arranger_run(g_arranger, all, measure, nullptr, &g_arena, &g_reason, &g_wrong);
}

static bool near_to(double a, double b) {
    return fabs(a - b) < 0.02;
}

static bool is_at(const ArrangedBox *box, double x, double y, double width, double height) {
    return near_to(box->x, x) && near_to(box->y, y) && near_to(box->box_width, width) &&
           near_to(box->box_height, height);
}

static bool line_is(const ArrangedLine *line, const char *text, double x, double y) {
    return text_equals(line->text, text) && near_to(line->x, x) && near_to(line->y, y);
}

// Checks the places of all boxes, x, y, width and height each
static void check_places(const char *what, ArrangedBox *boxes, int count, const double (*places)[4]) {
    char        text[200] = "";
    Arrangement all       = { .boxes = boxes, .count = count, .width = 200, .height = 100 };
    bool        ok        = run(&all);
    if (!ok) {
        snprintf(text, sizeof(text), "%s (box %d)", g_reason, g_wrong);
    }
    for (int i = 0; i < count && ok; i++) {
        ok = is_at(&boxes[i], places[i][0], places[i][1], places[i][2], places[i][3]);
        snprintf(text, sizeof(text), "box %d is at %.2f, %.2f, %.2f x %.2f", i, boxes[i].x, boxes[i].y,
                 boxes[i].box_width, boxes[i].box_height);
    }
    check(ok, what, text);
    arena_reset(&g_arena, 0);
}

#define CHECK_PLACES(what, boxes, ...)                                                                                 \
    check_places(what, boxes, sizeof(boxes) / sizeof((boxes)[0]), (const double[][4]){ __VA_ARGS__ })

#define FIXED(units) { .kind = SIZE_FIXED, .size = (units) }
#define GROW { .kind = SIZE_GROW }

static void check_boxes(void) {
    ArrangedBox row[] = {
        { .parent = -1, .is_row = true, .width = GROW, .height = GROW, .padding = 10, .gap = 5 },
        { .parent = 0, .width = FIXED(30), .height = FIXED(20) },
        { .parent = 0, .width = GROW, .height = GROW },
        { .parent = 0, .width = GROW, .height = FIXED(10) },
    };
    CHECK_PLACES("a row", row, { 0, 0, 200, 100 }, { 10, 10, 30, 20 }, { 45, 10, 70, 80 }, { 120, 10, 70, 10 });
    ArrangedBox column[] = {
        { .parent = -1, .width = GROW, .height = GROW, .gap = 10, .align = AT_LAST, .valign = AT_MIDDLE },
        { .parent = 0, .width = FIXED(30), .height = FIXED(20) },
        { .parent = 0, .width = FIXED(50), .height = FIXED(30) },
    };
    CHECK_PLACES("a column that aligns", column, { 0, 0, 200, 100 }, { 170, 20, 30, 20 }, { 150, 50, 50, 30 });
    ArrangedBox deep[] = {
        { .parent = -1, .width = GROW, .height = GROW },          { .parent = 0, .is_row = true, .padding = 3 },
        { .parent = 1, .width = FIXED(10), .height = FIXED(10) }, { .parent = 1, .padding = 2 },
        { .parent = 3, .width = FIXED(20), .height = FIXED(40) }, { .parent = 0, .width = GROW, .height = GROW },
    };
    CHECK_PLACES("a box is as large as what is in it", deep, { 0, 0, 200, 100 }, { 0, 0, 40, 50 }, { 3, 3, 10, 10 },
                 { 13, 3, 24, 44 }, { 15, 5, 20, 40 }, { 0, 50, 200, 50 });
    ArrangedBox limits[] = {
        { .parent = -1, .is_row = true, .width = GROW, .height = GROW },
        { .parent = 0, .width = { .kind = SIZE_GROW, .max = 40 }, .height = { .kind = SIZE_FIT, .min = 15 } },
        { .parent = 0, .width = { .kind = SIZE_FIT, .min = 25 }, .height = { .kind = SIZE_FIT, .max = 30 } },
        { .parent = 2, .width = FIXED(10), .height = FIXED(60) },
        { .parent = 0, .width = GROW },
    };
    CHECK_PLACES("limits of a size", limits, { 0, 0, 200, 100 }, { 0, 0, 40, 15 }, { 40, 0, 25, 30 }, { 40, 0, 10, 60 },
                 { 65, 0, 135, 0 });
    ArrangedBox small[] = {
        { .parent = -1, .width = FIXED(50), .height = FIXED(40) },
        { .parent = 0, .width = FIXED(20), .height = FIXED(30) },
        { .parent = 0, .width = FIXED(20) },
        { .parent = 2, .width = FIXED(10), .height = FIXED(30) },
    };
    CHECK_PLACES("what has no room keeps its height", small, { 0, 0, 50, 40 }, { 0, 0, 20, 30 }, { 0, 30, 20, 30 },
                 { 0, 30, 10, 30 });
}

static ArrangedBox text_box(int parent, const char *text) {
    return (ArrangedBox){ .parent = parent, .text = text_of(text), .size = 10 };
}

static void check_texts(void) {
    ArrangedBox boxes[] = { { .parent = -1, .width = FIXED(60), .padding = 5 },
                            text_box(0, "one two three"),
                            { .parent = 0, .width = FIXED(20), .height = FIXED(10) } };
    CHECK_PLACES("a text wraps, and moves what is below it", boxes, { 0, 0, 60, 45 }, { 5, 5, 50, 25 },
                 { 5, 30, 20, 10 });
    Arrangement all = { .boxes = boxes, .count = 3, .width = 200, .height = 100 };
    check(run(&all) && all.line_count == 2 && line_is(&all.lines[0], "one two", 5, 5) &&
              line_is(&all.lines[1], "three", 5, 17.5) && all.lines[1].box == 1,
          "its lines", "they are others");

    boxes[1]         = text_box(0, "a\n\n b \nccc\n");
    boxes[1].padding = 1;
    boxes[1].width   = (SizeRule)GROW;
    boxes[1].align   = AT_LAST;
    check(run(&all) && all.line_count == 3 && line_is(&all.lines[0], "a", 49, 6) && near_to(all.lines[1].y, 6 + 25) &&
              line_is(&all.lines[2], "ccc", 39, 6 + 37.5) && near_to(boxes[1].box_height, 5 * 12.5 + 2),
          "line breaks, and texts at the right", "they are others");

    boxes[1]        = text_box(0, "\n");
    boxes[1].height = (SizeRule)FIXED(3);
    check(run(&all) && all.line_count == 0 && is_at(&boxes[1], 5, 5, boxes[1].box_width, 3), "only a line break",
          "it is something else");
    boxes[1] = text_box(0, "");
    check(run(&all) && all.line_count == 0 && near_to(boxes[1].box_height, 12.5), "an empty text has the height of one",
          "it has not");
    boxes[1] = text_box(0, "wwwwwwwwwwwwwwwwwwww a");
    check(run(&all) && all.line_count == 2 && line_is(&all.lines[0], "wwwwwwwwwwwwwwwwwwww", 5, 5) &&
              line_is(&all.lines[1], "a", 5, 17.5),
          "a word that is wider than its box", "it is lost");
    boxes[1]         = text_box(0, "ab");
    boxes[1].is_bold = true;
    boxes[1].size    = 20.5;
    check(run(&all) && near_to(boxes[1].box_width, 41) && near_to(boxes[1].box_height, 25.625),
          "size and weight of a text", "they are not used");
    arena_reset(&g_arena, 0);

    // Clay finds texts by 32 bits of a hash, which these two share. It takes the words of the first one for the second
    boxes[1]       = text_box(0, "79590 words that need much more room than the other text");
    boxes[2]       = text_box(0, "6886");
    boxes[2].width = (SizeRule)FIXED(1);
    bool is_inside = run(&all);
    for (int i = 0; i < all.line_count; i++) {
        char part[100];
        snprintf(part, sizeof(part), "%.*s", (int)all.lines[i].text.length, all.lines[i].text.data);
        is_inside = is_inside && strstr(all.lines[i].box == 1 ? boxes[1].text.data : boxes[2].text.data, part);
    }
    check(is_inside, "a text that Clay takes for another one", "it shows what is beside it");

    char        many[60];
    ArrangedBox one = text_box(-1, many);
    all             = (Arrangement){ .boxes = &one, .count = 1, .width = 200, .height = 100 };
    snprintf(many, sizeof(many), "the same text");
    one.text    = text_of(many);
    bool ok     = run(&all);
    int  before = g_measured;
    for (int i = 0; i < 50; i++) {
        ok = run(&all) && ok;
    }
    check(ok && g_measured == before, "a text is measured once", "it is measured again");
    for (int i = 0; i < 30'000 && ok; i++) { // More than there is room for
        snprintf(many, sizeof(many), "%d frames and some more words", i);
        one.text = text_of(many);
        ok       = run(&all) && all.line_count == 1 && text_equals(all.lines[0].text, many) &&
                   near_to(one.box_width, (double)strlen(many) * 5);
        arena_reset(&g_arena, 0);
    }
    check(ok, "a text that is another one in each frame", g_reason != nullptr ? g_reason : "it is wrong");
}

static void check_scrolling(void) {
    ArrangedBox boxes[] = {
        { .parent = -1, .width = GROW, .height = GROW, .padding = 10 },
        { .parent = 0, .height = FIXED(20) },
        { .parent = 0, .width = GROW, .height = GROW, .scrolls = true, .padding = 5, .gap = 2 },
        { .parent = 2, .width = GROW, .height = FIXED(50) },
        { .parent = 2, .width = GROW, .height = FIXED(50) },
        { .parent = 0, .width = FIXED(30), .height = FIXED(20) },
    };
    CHECK_PLACES("a box that scrolls", boxes, { 0, 0, 200, 100 }, { 10, 10, 0, 20 }, { 10, 30, 180, 40 },
                 { 15, 35, 170, 50 }, { 15, 87, 170, 50 }, { 10, 70, 30, 20 });
    check(near_to(boxes[2].content_height, 112), "how high its content is", "it is another height");
    boxes[4].height = boxes[3].height = (SizeRule)GROW;
    CHECK_PLACES("one with less than it could show", boxes, { 0, 0, 200, 100 }, { 10, 10, 0, 20 }, { 10, 30, 180, 40 },
                 { 15, 35, 170, 14 }, { 15, 51, 170, 14 }, { 10, 70, 30, 20 });
    ArrangedBox inside[] = {
        { .parent = -1, .width = GROW, .height = GROW, .scrolls = true },
        { .parent = 0, .height = FIXED(80) },
        { .parent = 0, .width = GROW, .height = FIXED(60), .scrolls = true },
        text_box(2, "a\nb\nc\nd\ne\nf"),
    };
    CHECK_PLACES("one in another one", inside, { 0, 0, 200, 100 }, { 0, 0, 0, 80 }, { 0, 80, 200, 60 },
                 { 0, 80, 5, 75 });
    check(near_to(inside[0].content_height, 140) && near_to(inside[2].content_height, 75), "both contents",
          "they are others");
    inside[2].height = (SizeRule){ .kind = SIZE_FIT };
    Arrangement all  = { .boxes = inside, .count = 4, .width = 200, .height = 100 };
    check(!run(&all) && g_wrong == 2, "a box that scrolls cannot follow its content", "it is accepted");
}

// ---- Mistakes and extremes

static void check_refused(const char *what, Arrangement *all, int wrong) {
    char text[200];
    bool ok = run(all);
    snprintf(text, sizeof(text), "%s, box %d: %s", ok ? "accepted" : "refused", g_wrong,
             g_reason != nullptr ? g_reason : "no reason");
    check(!ok && g_reason != nullptr && g_wrong == wrong, what, text);
    arena_reset(&g_arena, 0);
}

static void check_mistakes(void) {
    static const double BAD[] = { -1, NAN, INFINITY, -INFINITY, 1e300, 1.1e6 };
    bool                ok    = true;
    for (size_t i = 0; i < sizeof(BAD) / sizeof(BAD[0]); i++) {
        for (int which = 0; which < 9; which++) {
            ArrangedBox boxes[] = { { .parent = -1 }, text_box(0, "a") };
            double     *all[]   = { &boxes[1].width.size,  &boxes[1].width.min,  &boxes[1].width.max,
                                    &boxes[1].height.size, &boxes[1].height.min, &boxes[1].height.max,
                                    &boxes[1].padding,     &boxes[1].gap,        &boxes[1].size };
            boxes[1].width.kind = boxes[1].height.kind = SIZE_FIXED;
            *all[which]                                = BAD[i];
            Arrangement arrangement                    = { .boxes = boxes, .count = 2, .width = 200, .height = 100 };
            ok = ok && !run(&arrangement) && g_wrong == 1 && g_reason != nullptr;
        }
        ArrangedBox box = { .parent = -1 };
        ok              = ok && !run(&(Arrangement){ .boxes = &box, .count = 1, .width = BAD[i], .height = 100 }) &&
                          !run(&(Arrangement){ .boxes = &box, .count = 1, .width = 100, .height = BAD[i] });
    }
    check(ok, "sizes that are none are refused", "one was accepted");

    ArrangedBox *many = calloc(ARRANGE_BOXES_MAX + 1, sizeof(*many));
    static char  breaks[9'500], long_line[10'002];
    Arrangement  all = { .boxes = many, .count = ARRANGE_BOXES_MAX + 1, .width = 200, .height = 100 };
    many[0].parent   = -1;
    check_refused("too many boxes", &all, -1);
    memset(breaks, '\n', sizeof(breaks) - 1);
    many[1]   = text_box(0, breaks);
    all.count = 2;
    check_refused("too many lines", &all, -1);
    memset(long_line, 'a', sizeof(long_line) - 1);
    many[1] = text_box(0, long_line);
    check_refused("a line without an end", &all, 1);
    memset(breaks, 'a', sizeof(breaks) - 1);
    for (size_t i = 1; i < sizeof(breaks) - 1; i += 2) {
        breaks[i] = ' ';
    }
    many[1]       = text_box(0, breaks);
    many[1].width = (SizeRule)FIXED(1);
    check(run(&all) && all.line_count == 4'750, "a line for each of many words", g_reason != nullptr ? g_reason : "");
    for (int i = 2; i < 5; i++) {
        many[i] = many[1];
    }
    all.count = 5;
    check_refused("too many lines after wrapping", &all, -1);
    many[1]         = text_box(0, "new here");
    all.count       = 2;
    g_measure_fails = true;
    check_refused("no memory for measuring", &all, -1);
    g_measure_fails = false;
    many[1]         = text_box(0, "endless");
    g_factor        = INFINITY;
    check_refused("a text without a size", &all, -1);
    g_factor = 1;
    many[1]  = text_box(0, "new here");
    check(run(&all) && near_to(many[1].box_width, 40), "it works again after that", "it does not");
    free(many);
}

static uint32_t g_random = 1;

static uint32_t pick(uint32_t count) {
    g_random = g_random * 1'664'525 + 1'013'904'223;
    return (g_random >> 8) % count;
}

static double any_size(void) {
    static const double SIZES[] = { 0, 1e-300, 1e-9, 0.004, 0.01, 0.3, 1, 7.7, 100, 1e3 / 3, 99'999.99, 1e6 };
    return SIZES[pick(sizeof(SIZES) / sizeof(SIZES[0]))];
}

static SizeRule any_rule(bool scrolls) {
    SizeRule rule = { .kind = scrolls ? 1 + pick(2) : pick(3), .size = any_size() };
    rule.min      = pick(4) == 0 ? any_size() : 0;
    rule.max      = pick(4) == 0 ? any_size() : 0;
    return rule;
}

static int64_t milliseconds(void) {
    return (int64_t)GetTickCount64();
}

// Clay itself could go around for ever here, when differences are smaller than what its numbers can hold
static void check_extremes(void) {
    static const char *const TEXTS[] = {
        "", " ", "  ", "\n", " \n ", "a", "a  b ", "\xFF\xFE", "some words to wrap", "\n\n\nx"
    };
    static ArrangedBox boxes[ARRANGE_BOXES_MAX];
    int64_t            longest = 0;
    bool               ok      = true;
    int                right   = 0;
    for (int round = 0; round < 1'500 && ok; round++) {
        int count    = round % 100 == 0 ? ARRANGE_BOXES_MAX : 1 + (int)pick(60);
        int path[24] = {}, depth = 0;
        for (int i = 0; i < count; i++) {
            bool can_enter = i > 0 && boxes[i - 1].text.data == nullptr && depth < 23;
            if (can_enter && (i == 1 || pick(3) == 0)) {
                path[depth++] = i - 1;
            } else if (depth > 1) {
                depth -= (int)pick((uint32_t)(depth < 4 ? depth : 4));
            }
            bool scrolls = pick(12) == 0;
            boxes[i]     = (ArrangedBox){ .parent  = i == 0 ? -1 : path[depth - 1],
                                          .is_row  = pick(2) == 0,
                                          .scrolls = scrolls,
                                          .align   = (Alignment)pick(3),
                                          .valign  = (Alignment)pick(3),
                                          .width   = any_rule(scrolls),
                                          .height  = any_rule(scrolls),
                                          .padding = pick(3) == 0 ? (double)pick(10'000) : 0,
                                          .gap     = pick(3) == 0 ? (double)pick(10'000) : 0 };
            if (i > 0 && !scrolls && pick(3) == 0) {
                boxes[i].text = text_of(TEXTS[pick(sizeof(TEXTS) / sizeof(TEXTS[0]))]);
                boxes[i].size = 1 + pick(1'000);
            }
        }
        Arrangement all   = { .boxes = boxes, .count = count, .width = any_size(), .height = any_size() };
        int64_t     start = milliseconds();
        if (run(&all)) {
            right++;
            for (int i = 0; i < count; i++) {
                ok = ok && isfinite(boxes[i].x) && isfinite(boxes[i].y) && boxes[i].box_width >= -0.01 &&
                     boxes[i].box_height >= -0.01 && isfinite(boxes[i].box_width) && isfinite(boxes[i].box_height);
            }
            for (int i = 0; i < all.line_count; i++) {
                ok = ok && all.lines[i].box >= 0 && all.lines[i].box < count && all.lines[i].text.length <= 20;
            }
        }
        longest = milliseconds() - start > longest ? milliseconds() - start : longest;
        arena_reset(&g_arena, 0);
    }
    char text[100];
    snprintf(text, sizeof(text), "%d were right, the longest took %lld ms", right, longest);
    check(ok && right > 1'000 && longest < 1'000, "any boxes at all have places, and soon", text);

    // One that is much too wide among many that differ a little. In single precision this never ends
    boxes[0] = (ArrangedBox){ .parent = -1, .is_row = true, .width = FIXED(100) };
    for (int i = 1; i < ARRANGE_BOXES_MAX; i++) {
        boxes[i] = (ArrangedBox){ .parent = 0, .width = { .kind = SIZE_FIT, .min = 0 } };
        if (i % 2 == 0) {
            boxes[i]        = (ArrangedBox){ .parent = i - 1, .width = { .kind = SIZE_FIXED, .size = 1000 + i / 7.0 } };
            boxes[i].height = (SizeRule)FIXED(1);
        }
    }
    int64_t start = milliseconds();
    ok            = run(&(Arrangement){ .boxes = boxes, .count = ARRANGE_BOXES_MAX, .width = 100, .height = 100 });
    snprintf(text, sizeof(text), "%lld ms", milliseconds() - start);
    check(ok && milliseconds() - start < 1'500, "a row that is much too full", text);
}

static void check_speed(void) {
    static ArrangedBox boxes[1'000];
    static char        texts[1'000][24];
    boxes[0] = (ArrangedBox){ .parent = -1, .width = GROW, .height = GROW };
    for (int i = 1; i < 1'000; i++) {
        snprintf(texts[i], sizeof(texts[i]), "text number %d", i);
        boxes[i] = i % 4 == 1 ? (ArrangedBox){ .parent = 0, .is_row = true, .width = GROW, .padding = 4 }
                              : text_box(i - 1 - (i - 2) % 4, texts[i]);
    }
    LARGE_INTEGER from, to, frequency;
    Arrangement   all = { .boxes = boxes, .count = 1'000, .width = 800, .height = 600 };
    bool          ok  = run(&all);
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&from);
    for (int i = 0; i < 100; i++) {
        ok = run(&all) && ok;
        arena_reset(&g_arena, 0);
    }
    QueryPerformanceCounter(&to);
    double ms = (double)(to.QuadPart - from.QuadPart) * 1000 / (double)frequency.QuadPart / 100;
    char   text[100];
    snprintf(text, sizeof(text), "1,000 boxes take %.2f ms", ms);
    check(ok && ms < 50, text, "that is too long");
}

int main(void) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (!app_open(&g_app, &PACKAGE) || !arena_create(&g_arena, 64 << 20)) {
        check(false, "an app", "there is none");
        return test_end();
    }
    size_t before = g_app.memory;
    g_arranger    = arranger_create(&g_app);
    check(g_arranger != nullptr && g_app.memory > before, "its memory counts for the app", "it does not");
    if (g_arranger != nullptr) {
        check_boxes();
        check_texts();
        check_scrolling();
        check_mistakes();
        check_extremes();
        check_speed();
    }
    arranger_destroy(g_arranger);
    check(g_app.memory == before, "all of it is given back", "some is not");
    arranger_destroy(nullptr);
    arena_destroy(&g_arena);
    app_close(&g_app);
    return test_end();
}
