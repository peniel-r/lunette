// A control whose pixels come from the GPU. A child window shows them; the mouse and the keyboard stay with the window
// around it, as for all controls.
//
// A frame: the clock says that the screen is ready, the function of the script records what it wants to show, and when
// it has returned, the record goes to the GPU. Then the next frame may begin. The first one waits until the driver is
// loaded, while everything else goes on.
#ifndef LUNETTE_CANVAS_H
#define LUNETTE_CANVAS_H

#include "gpu/gpu.h"
#include "ui/clock.h"
#include "ui/keys.h"
#include "ui/ui.h"

constexpr int CANVAS_BUTTONS = 5; // Left, right, middle, back, forward

typedef struct {
    Callback on_key, on_text, on_move, on_button, on_wheel;
    bool     takes_keys;                               // Can have the focus
    bool     keys[KEY_COUNT], buttons[CANVAS_BUTTONS]; // What is down
    double   x, y, dx, dy; // Where the mouse is, and how far it has moved since on_move was called
    bool     was_here, has_moved, is_telling_move;
    bool     is_captured; // The mouse
    POINT    kept_at;     // Where it comes back
    POINT    absolute;    // Of a mouse that does not tell how far it has moved
    bool     has_absolute;
} CanvasInput;

struct CanvasView {
    Control    *control;
    CanvasView *next; // All of the app
    Draw       *draw;
    uint32_t    background;
    bool        has_background; // Otherwise it is the one of the window
    Callback    on_frame;
    bool        is_animated; // A frame after each other. Otherwise only when something asks for one

    // Of the window that it is in. All nullptr while it is in none
    HWND       outer, child; // `outer` is what groups that scroll leave visible of `child`
    GpuWindow *window;
    float      scale;
    int        width_px, height_px;
    bool       is_visible;

    // Frames
    bool        is_wanted;  // Also when it is not animated
    bool        is_waiting; // For the clock
    bool        is_running; // The function. The canvas has another user then
    bool        is_stopped; // The function has failed, or there is no GPU
    bool        is_late;    // The last record is not shown yet, because the GPU is busy
    bool        is_current; // The last record is what the child window shows
    Callback    running;
    Handle      painter;
    int64_t     last;  // When the last frame began. 0: there was none
    uint64_t    shown; // How many frames went to the GPU
    CanvasInput input;
};

[[nodiscard]] bool canvas_create(Control *control); // False without memory
void               canvas_destroy(Control *control);
void               canvas_forget_callbacks(Control *control);
void               canvas_on_frame(Control *control, Callback run); // Takes it
void               canvas_set_animated(Control *control, bool on);
void               canvas_redraw(Control *control); // Soon
void               canvas_place(Control *control);  // After its box or something around it has changed
void               canvas_leave(Control *control);  // It is in no window any more
void               canvas_lose_device(Ui *ui);      // All canvases begin again with another one
void               canvas_stop_all(Ui *ui);         // When the app ends, after all canvases

// ---- canvas_input.c. Places are in the window

bool canvas_takes_focus(const Control *control);
void canvas_key(Control *control, WPARAM key, LPARAM data, bool is_down); // As in WM_KEYDOWN
void canvas_character(Control *control, const wchar_t *text, int length); // One, which can have two units
bool canvas_is_down(const Control *control, Text name, bool *is_down);    // False: there is no such key
void canvas_move(Control *control, float x, float y);
void canvas_mouse_by(Control *control, double dx, double dy); // While it is captured
void canvas_raw_input(Control *control, LPARAM lparam);       // As in WM_INPUT
void canvas_button(Control *control, int button, bool is_down, float x, float y);
bool canvas_has_button_down(const Control *control);
bool canvas_wheel(Control *control, double dx, double dy); // In notches, to the right and down. False: nobody asked
bool canvas_capture(Control *control, bool on);            // Whether it has the mouse now
void canvas_drop_buttons(Control *control);
void canvas_let_go(Control *control); // Of all keys and buttons, and of the mouse

#endif
