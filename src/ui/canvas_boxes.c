// The boxes of `layout` on a canvas: which one the mouse is at, clicks, and how far they are scrolled. While a frame is
// recorded, the user still sees the boxes of the one before, so there are two lists.
#include "ui/canvas.h"

#include <math.h>
#include <string.h>

struct BoxList {
    App    *app;
    int     users, count, capacity; // users: the canvas, and clicks that wait for their function
    LiveBox boxes[];
};

static size_t size_of(int capacity) {
    return sizeof(BoxList) + (size_t)capacity * sizeof(LiveBox);
}

static void list_release(BoxList *list) {
    if (list == nullptr || --list->users > 0) {
        return;
    }
    for (int i = 0; i < list->count; i++) {
        callback_release(list->app, list->boxes[i].on_click);
    }
    app_free(list->app, list, size_of(list->capacity));
}

// ---- Frames

bool canvas_boxes_add(CanvasView *view, const LiveBox *boxes, int count) {
    BoxList *list = view->next_boxes;
    int      old = list != nullptr ? list->count : 0, room = list != nullptr ? list->capacity : 0;
    if (old + count > room) {
        int      capacity = old + count > 2 * room ? old + count : 2 * room;
        App     *app      = view->control->ui->app;
        BoxList *larger   = app_allocate(app, size_of(capacity));
        if (larger == nullptr) {
            return false;
        }
        *larger = (BoxList){ .app = app, .users = 1, .count = old, .capacity = capacity };
        if (list != nullptr) {
            memcpy(larger->boxes, list->boxes, (size_t)old * sizeof(LiveBox));
            app_free(app, list, size_of(list->capacity)); // Its functions have moved
        }
        view->next_boxes = list = larger;
    }
    for (int i = 0; i < count; i++) {
        list->boxes[old + i] = boxes[i];
        list->boxes[old + i].parent += boxes[i].parent >= 0 ? old : 0;
        list->count++;
    }
    return true;
}

static bool contains(const LiveBox *box, double x, double y) { // In pixels
    const double *m = box->from_pixels;
    double        u = m[0] * x + m[2] * y + m[4] - box->place[0], v = m[1] * x + m[3] * y + m[5] - box->place[1];
    return x >= box->clip.left && x < box->clip.right && y >= box->clip.top && y < box->clip.bottom && u >= 0 &&
           v >= 0 && u < box->place[2] && v < box->place[3];
}

// The last one that was drawn there. nullptr: none, or the mouse is somewhere else
static LiveBox *box_at_mouse(const CanvasView *view) {
    BoxList *list = view->boxes;
    if (list != nullptr && view->input.is_over && !view->input.is_captured) {
        double x = view->input.x * (double)view->scale, y = view->input.y * (double)view->scale;
        for (int i = list->count - 1; i >= 0; i--) {
            if (contains(&list->boxes[i], x, y)) {
                return &list->boxes[i];
            }
        }
    }
    return nullptr;
}

static LiveBox *box_around(const CanvasView *view, const LiveBox *box) {
    return box->parent >= 0 ? &view->boxes->boxes[box->parent] : nullptr;
}

void canvas_boxes_hover(CanvasView *view) {
    uint64_t keys[CANVAS_HOVERED_MAX] = {};
    int      count                    = 0;
    for (const LiveBox *box = box_at_mouse(view); box != nullptr; box = box_around(view, box)) {
        if (box->has_hover && count < CANVAS_HOVERED_MAX) {
            keys[count++] = box->key;
        }
    }
    if (memcmp(keys, view->hovered, sizeof(keys)) != 0) {
        memcpy(view->hovered, keys, sizeof(keys));
        canvas_want(view);
    }
}

bool canvas_box_is_hovered(const CanvasView *view, uint64_t key) {
    for (int i = 0; i < CANVAS_HOVERED_MAX; i++) {
        if (view->hovered[i] == key) {
            return true;
        }
    }
    return false;
}

void canvas_boxes_show(CanvasView *view) {
    list_release(view->boxes);
    view->boxes      = view->next_boxes;
    view->next_boxes = nullptr;
    canvas_boxes_hover(view); // They can have moved
}

void canvas_boxes_drop(CanvasView *view) {
    list_release(view->next_boxes);
    view->next_boxes = nullptr;
}

void canvas_boxes_forget(CanvasView *view) {
    canvas_boxes_drop(view);
    list_release(view->boxes);
    view->boxes   = nullptr;
    view->pressed = 0;
    memset(view->hovered, 0, sizeof(view->hovered));
}

// ---- The mouse

static const LiveBox *button_at_mouse(const CanvasView *view) {
    const LiveBox *box = box_at_mouse(view);
    while (box != nullptr && box->on_click == 0) {
        box = box_around(view, box);
    }
    return box;
}

void canvas_boxes_press(CanvasView *view) {
    const LiveBox *button = button_at_mouse(view);
    view->pressed         = button != nullptr ? button->key : 0;
}

static void click_ended(void *user, bool) {
    list_release(user);
}

void canvas_boxes_click(CanvasView *view) {
    const LiveBox *button = button_at_mouse(view);
    if (button == nullptr || button->key != view->pressed) {
        return;
    }
    view->boxes->users++; // The next frame has other functions. This one still has to run
    event_call(view->control->ui->app,
               &(EventCall){ .callback = button->on_click, .ended = click_ended, .user = view->boxes });
}

static void scroll_to(BoxList *list, uint64_t key, double scroll) {
    for (int i = 0; list != nullptr && i < list->count; i++) {
        if (list->boxes[i].key == key) {
            list->boxes[i].scroll = scroll;
        }
    }
}

bool canvas_boxes_wheel(CanvasView *view, double by) {
    bool has_any = false;
    for (LiveBox *box = by != 0 ? box_at_mouse(view) : nullptr; box != nullptr; box = box_around(view, box)) {
        double scroll = fmin(fmax(box->scroll + by, 0), box->scroll_max);
        has_any       = has_any || box->scroll_max > 0;
        if (scroll != box->scroll) { // Otherwise it is at its end, and the one around it goes on
            scroll_to(view->next_boxes, box->key, scroll);
            box->scroll = scroll;
            canvas_want(view);
            return true;
        }
    }
    return has_any;
}

double canvas_box_scroll(const CanvasView *view, uint64_t key) {
    const BoxList *list = view->boxes;
    for (int i = 0; list != nullptr && i < list->count; i++) {
        if (list->boxes[i].key == key) {
            return list->boxes[i].scroll;
        }
    }
    return 0;
}
