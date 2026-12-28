// Windows and the controls in them. Knows nothing of Lua: what the user does is posted as an event. Sizes and positions
// are in device-independent pixels (1/96 inch) of the client area of the window. Only for the main thread.
//
// Who owns what: a control belongs to the group it is in, and to the script as long as that can reach it. A window
// belongs to the user as long as it is open, and to the script in the same way.
#ifndef LUNETTE_UI_H
#define LUNETTE_UI_H

#include "kernel/module.h"
#include "render/render.h"
#include "ui/accessible.h"
#include "ui/edit.h"
#include "ui/motion.h"

#include <stdlib.h>
#include <windows.h>

typedef struct Control    Control;
typedef struct Icon       Icon;       // See icon.c
typedef struct CanvasView CanvasView; // See canvas.h
typedef struct Window     Window;
typedef struct Menu       Menu;

// Many texts in one block
typedef struct {
    wchar_t *text;
    size_t  *ends; // Where each one ends and the next begins
    size_t   count, size;
} Strings;

typedef struct {
    uint32_t background, text, dim, disabled;
    uint32_t pastel, frost;             // Behind content that stays, and behind what frames it. Both opaque
    uint32_t field;                     // Behind what holds input or many things: deeper than the background
    uint32_t control, hovered, pressed; // Behind what can be clicked
    uint32_t border, mark;              // Around it, and around what is switched on and off
    uint32_t accent, on_accent;
    uint32_t selection, on_selection; // In lists and texts
    uint32_t focus;
    bool     is_dark, is_contrast; // A contrast theme decides all colors, so there are no others
} Style;

// Everything about windows that an app has
typedef struct {
    App             *app;
    Renderer        *renderer; // Created with the first window
    Style            style;
    float            line;       // The height of a line of text
    float            text_scale; // As set in Windows for accessibility
    int              last_id;
    bool             has_com; // Screen readers need it on this thread
    Window          *first;
    CanvasView      *canvases;
    int              motion;       // For tests: 1 always, -1 never. 0: as Windows is set
    HWINEVENTHOOK    desktop_hook; // As long as a window is on the desktop
    struct Gpu      *gpu;          // Created with the first frame of a canvas. It stays until the app ends
    struct Clock    *clock;        // As well
    HWND             clock_target;
    int              gpu_losses;
    struct Driver   *driver;   // While it loads
    struct Arranger *arranger; // From the first `layout` to the end of the last canvas
} Ui;

typedef enum {
    CONTROL_COLUMN,
    CONTROL_ROW,
    CONTROL_SPACE,
    CONTROL_LABEL,
    CONTROL_BUTTON,
    CONTROL_SWITCH,
    CONTROL_CHECK,
    CONTROL_CHOICE,
    CONTROL_SLIDER,
    CONTROL_PROGRESS,
    CONTROL_INPUT,
    CONTROL_EDITOR,
    CONTROL_LIST,
    CONTROL_TABLE,
    CONTROL_TABS, // Has a column for each page
    CONTROL_MENU, // In the bar at the top of a window
    CONTROL_CANVAS,
    CONTROL_GRAPH,
    CONTROL_RING, // Its `text` is in the middle, and `hint` says what it is about
    CONTROL_ICON, // Its `text` says what can be seen
} ControlKind;

typedef enum { LABEL_PLAIN, LABEL_DIM, LABEL_STRONG, LABEL_TITLE } LabelStyle;

constexpr float FONT_SIZE = 14, ICON_SIZE = 16;

typedef struct {
    float width; // 0: a share of what is left
    bool  is_right;
} Column;

// How far a control has come on its way to its present state, from 0 to 1
typedef struct {
    float    hot, pressed, active, ring, on; // `active` has the focus, and `ring` shows it
    Spring   knob;                           // Of a switch
    size_t   part;                           // A row or a tab, from 1
    float    part_hot;
    unsigned frame; // When it was drawn, 0: never. If it was not there in the frame before, nothing moves
} Motion;

struct Control {
    Ui         *ui;
    ControlKind kind;
    int         users;  // Its group, the script, and whoever works with it right now
    int         id;     // For screen readers
    Window     *window; // Only of the outermost one
    Control    *parent, *first, *last, *next, *previous;

    // As the app wants it
    WideText    text, hint;    // A label, or what stands above a control. Then what an empty input shows, or the
                               // name of a button that has only an icon
    float       width, height; // 0: as large as it needs to be
    float       gap, padding;  // Of groups
    bool        grows, is_disabled, is_hidden;
    bool        scrolls;               // Of a column
    bool        is_pastel;             // Of a group: it has the surface of a window behind it
    bool        is_default, is_cancel; // Of a button: Enter and Escape
    bool        has_state;             // Of a button: it stands for something that is on or off
    bool        is_password;           // Of an input
    LabelStyle  label_style;
    Callback    on_change, on_use;        // on_use: a click, Enter or a double click
    bool        is_on;                    // Of a switch, a check box or a button
    double      value, least, most, step; // Of a slider, a progress bar or a ring. `most` of a graph, 0: as needed
    size_t      selected;                 // Starts at 1. 0: none
    Strings     items;                    // Of a choice, a list or tabs. Of a table all cells, row by row
    Strings     titles;                   // Of the columns of a table
    Column     *columns;
    Edit        edit;
    CanvasView *canvas;
    float       text_size; // Of a label or a ring. 0: the usual one
    TextAlign   align;     // Of a label
    bool        has_color; // Of a label, or of what shows a value
    uint32_t    color;
    float      *values; // Of a graph, the newest one at the end
    size_t      value_count, value_max;
    bool        has_bars;
    Menu       *menu;      // Of the right button of the mouse, or that opens from the bar
    Icon       *icon;      // Of a button or an icon. nullptr: none
    float       icon_size; // Without the size of text in Windows, which it follows

    // Where it is, set by layout.c
    Box      box;
    float    offset; // How far it is scrolled
    Layout  *label;  // Of `text`
    float    label_width;
    float    natural; // Its width without a limit. Below 0: not known yet
    float    wanted;  // Where the caret of an editor would be if the line were long enough. Below 0: where it is
    Layout  *content; // Of the text that is edited
    float    content_width;
    Image   *drawing; // Of `icon`, in this size and color
    int      drawing_px;
    uint32_t drawing_color;
    Motion   motion;
};

typedef enum {
    LAYER_NORMAL,
    LAYER_TOP,     // Above all other windows
    LAYER_DESKTOP, // Behind them. Stays when Windows shows the desktop
} Layer;

struct Window {
    Ui         *ui;
    int         users;
    Window     *next;
    HWND        handle; // nullptr once it is closed
    Surface    *surface;
    Accessible *accessible;
    Control    *root, *bar, *content; // The outermost one, and in it the menus and what the app has added
    Callback    on_close, on_move;
    float       dpi;
    bool        is_resizable, needs_layout, is_active;
    Style       style;     // The one of the Ui, or one that goes with the background
    bool        has_frame; // Without one, the user moves it by what is no control
    bool        is_lifted; // On the desktop, above the desktop that Windows has brought to the front
    bool        has_background;
    uint32_t    background;
    float       radius;
    bool        is_frost;   // What is behind it shows through, blurred, if `is_clear`
    bool        is_clear;   // Windows can do that, and the user wants it
    int         backdrop;   // What Windows was told about it last, see show_backdrop
    bool        is_waiting; // For the answer to a question, and takes no clicks
    float       veil;       // How far it has faded for that, from 0 to 1
    HWND        tip;        // See tip.c. nullptr until there is something to say
    wchar_t     tip_text[80];
    size_t      tip_length; // 0: it says nothing now
    RECT        tip_area;
    Layer       layer;
    RECT        moved_from;  // Where the user began to move it
    bool        shows_focus; // Since the keyboard was used
    Control    *focus, *hot; // What the keyboard and the pointer are at

    // What is pressed
    enum { DRAG_NONE, DRAG_PRESS, DRAG_SLIDER, DRAG_TEXT, DRAG_THUMB, DRAG_CANVAS } drag;
    Control *dragged;
    float    drag_from; // Of the thumb of a scroll bar
    int      clicks;
    DWORD    click_time;
    POINT    click_at;
    float    wheel;     // Less than one step
    bool     alt_alone; // Alt was pressed, and nothing else since
    wchar_t  half;      // The first unit of a character
    LPARAM   key_data;  // Of the message for window_key: which key it is, by its place
    float    pointer_x, pointer_y;
    size_t   hot_part;  // The row or the tab at the pointer when it was drawn
    unsigned frame;     // How often it was drawn
    bool     is_moving; // Something has not arrived, so there will be another frame soon
    LONGLONG drawn_at;  // Of QueryPerformanceCounter
    int      blinks;    // How often the caret has changed since it moved. It ends after a while, to save power
};

// ---- control.c

Ui *ui_of(App *app); // nullptr without memory

[[nodiscard]] bool wide_text_set(App *app, WideText *text, Text value);
void               wide_text_free(App *app, WideText *text);
[[nodiscard]] bool strings_set(App *app, Strings *strings, const Value *texts, size_t count);
// Of lists of texts, each cut or filled to `width` texts
[[nodiscard]] bool strings_set_rows(App *app, Strings *strings, const Value *rows, size_t count, size_t width);
void               strings_free(App *app, Strings *strings);
WideText           strings_at(const Strings *strings, size_t index); // A part of the block. Empty beyond the end

Control *control_create(Ui *ui, ControlKind kind); // One user: the caller. nullptr without memory
void     control_hold(Control *control);
void     control_release(Control *control);
void     control_forget_callbacks(Control *control);
bool     control_can_add(const Control *group,
                         const Control *control); // It has no place yet, and does not contain the group
void     control_add(Control *group, Control *control);
void     control_remove(Control *control); // From its group

Window  *control_window(const Control *control);     // nullptr: it is in none
Control *control_page(const Control *tabs);          // The one that is shown. nullptr: none
bool     control_is_shown(const Control *control);   // Among its siblings
bool     control_is_enabled(const Control *control); // With all groups around it
Control *control_after(const Control *root,
                       const Control *control); // The next one in the order of reading. nullptr: end
Control *control_next(const Control *root, const Control *control); // Also those that are hidden
size_t   control_rows(const Control *control);                      // Of a list or a table
void     control_changed(Control *control, bool needs_layout);      // Draws it again soon
// Of a graph: room for this many. False without memory
[[nodiscard]] bool control_create_values(Control *graph, size_t max);
void               control_push(Control *graph, double value); // The oldest one goes when there is no room

// ---- icon.c

// An SVG file, which every control that shows it draws in its own size and color. One user: the caller. Copies the
// file. nullptr without memory
Icon *icon_create(App *app, const char *svg, size_t length);
void  icon_hold(Icon *icon);
void  icon_release(Icon *icon); // nullptr is fine
// With this instead of `currentColor`. nullptr if it cannot be drawn. Not while a window is drawn
Image *icon_draw(const Icon *icon, Renderer *renderer, uint32_t color, int size_px);

// ---- layout.c

float control_icon_size(const Control *control);  // 0: it has none
float control_icon_width(const Control *control); // With the gap to the text

float   ui_row_height(const Ui *ui); // Of a control
float   list_row_height(const Ui *ui);
float   control_height(Control *control, float width); // That it needs with this width
float   control_natural_width(Control *control);
void    control_place(Control *control, Box box); // And all in it
Box     control_body(const Control *control);     // Without the text above it
Box     control_view(const Control *control);     // The part of its box that groups which scroll leave visible
Layout *control_label(Control *control, float width);
Layout *control_content(Control *control); // Of an input or an editor

// What can be scrolled. False if it cannot
bool  control_scroller(Control *control, Box *view, float *content);
Box   scroll_thumb(Box view, float content, float offset);
void  control_scroll_to(Control *control, float offset);
void  control_reveal(Control *control); // Scrolls the groups around it
void  control_reveal_row(Control *control, size_t row);
void  control_reveal_caret(Control *control);
Box   edit_box(const Control *control); // Where its text is, without scrolling
float column_width(const Control *table, size_t column);
Box   tab_box(Control *tabs, size_t page); // Its header
float slider_place(const Control *slider); // 0 to 1
Box   slider_track(const Control *slider);

// ---- style.c

Style style_get(void);
Style style_on(uint32_t background);              // As far as Windows leaves the colors to the app
Style style_on_frost(Style style, bool is_clear); // With a background that lets a little through, or none of it
float text_scale_get(void);
// Surfaces get their hue from `tint`. `accent` becomes darker or lighter if it could not be seen on them
Style    style_make(uint32_t accent, uint32_t tint, bool is_dark);
uint32_t color_mix(uint32_t from, uint32_t to, float part);
float    color_contrast(uint32_t a, uint32_t b); // Of WCAG, 1 to 21

// ---- draw.c

bool     window_draw(Window *window);                                   // False when the device is lost
WideText slider_text(const Control *slider, wchar_t buffer[static 32]); // Its value

// ---- input.c

bool     control_takes_focus(const Control *control);
void     control_use(Control *control);                  // As a click does
void     control_select(Control *control, size_t index); // These two are for the user: they post on_change
void     control_set_value(Control *control, double value);
double   control_fit_value(const Control *control, double value); // Into the limits and steps of a slider
void     control_edited(Control *control, bool is_changed);       // After the text or the caret has changed
void     control_replace_text(Control *control, WideText text);   // What is selected, by the user
void     window_set_focus(Window *window, Control *control, bool by_keyboard);
Control *window_at(Window *window, float x, float y); // The innermost one. nullptr: none
size_t   window_hot_part(Window *window);             // The row or the tab at the pointer, from 1. 0: none
void     window_mouse_move(Window *window, float x, float y);
bool     window_mouse_down(Window *window, float x, float y, int clicks, bool shift); // False: nothing is there
void     window_mouse_up(Window *window, float x, float y);
// A button on a canvas, from 0. False: it is not for one
void     window_set_hot(Window *window, Control *control); // Where the mouse is. nullptr: outside
bool     window_canvas_button(Window *window, int button, bool is_down, float x, float y);
Control *window_canvas(const Window *window);          // That has the keyboard. nullptr: none
Control *window_captured_canvas(const Window *window); // That has the mouse for itself
void     window_mouse_wheel(Window *window, float x, float y, float right, float down); // In notches
void     window_open_menu(Window *window, float x, float y, bool by_mouse);             // The one of the right button
bool     window_key(Window *window, WPARAM key, bool control, bool shift, bool alt);    // False: Windows may use it
void     window_character(Window *window, wchar_t c);

// ---- menu.c

typedef struct MenuItem {
    WideText text, key_text; // Without a text it is a line
    WORD     key;            // 0: none
    bool     needs_control, needs_shift, needs_alt;
    Callback on_click;
    bool     is_disabled, is_checked;
    Menu    *inside;
} MenuItem;

struct Menu {
    int       users; // Its control or window, and whoever shows it right now
    MenuItem *items;
    size_t    count;
};

// From a list of records as in ui.c of the modules. nullptr if something is wrong, with the reason
Menu *menu_create(App *app, const Value *items, Error *error);
void  menu_free(App *app, Menu *menu);
// Shows a menu of Windows and waits, while tasks go on. Posts on_click. In pixels of the screen
void menu_show(Window *window, Menu *menu, POINT at);
// Returns the chosen one, from 1. 0: none
size_t menu_choose(Window *window, const Strings *items, size_t selected, POINT at);
bool   menu_key(App *app, const Menu *menu, WPARAM key, bool control, bool shift, bool alt); // Whether one has this key

// ---- tip.c

void tip_follow(Window *window, UINT message, WPARAM wparam, LPARAM lparam); // After each message of the mouse
void tip_restyle(Window *window);

// ---- window.c

typedef struct {
    Text     title;
    float    width, height; // Of the client area. 0: as needed
    bool     is_resizable;
    Callback on_close, on_move;
    Menu    *bar_menus; // Belongs to the window afterwards, also after a failure
    bool     has_place, has_frame;
    int      x, y;          // Of the whole window, in pixels of the screen
    bool     is_in_taskbar; // And in Alt+Tab
    bool     is_click_through;
    Layer    layer;
    bool     has_background;
    uint32_t background; // 0xAARRGGBB
    float    radius;     // Without a frame
    bool     is_frost;   // Only without a frame and a background
} WindowOptions;

// Shows it. `content` belongs to the window if this succeeds, which then has two users: the user and the caller
Window *window_create(Ui *ui, const WindowOptions *options, Control *content, Error *error);
void    window_release(Window *window);
void    window_close(Window *window);     // It stays as a shell for whoever has it
bool    ui_prepare(Ui *ui, Error *error); // Needed before any text can be measured
void    window_redraw(Window *window, bool needs_layout);
void    window_update(Window *window); // Lays it out now if that is needed
void    window_set_title(Window *window, Text title);
// These do nothing once it is closed
bool  window_place(const Window *window, RECT *place); // In pixels of the screen. False once it is closed
void  window_move(Window *window, int x, int y);
void  window_set_layer(Window *window, Layer layer);
void  window_set_click_through(Window *window, bool on);
void  window_forget(Window *window, Control *control); // It has left the window
POINT window_to_screen(const Window *window, float x, float y);
bool  window_is_typing(const Window *window, const Control *control); // It has the focus
void  window_caret_moved(Window *window); // Shows it, and tells input methods and magnifiers where it is
void  ui_restyle(Ui *ui);                 // After Windows has other colors or another size of text

// Tasks go on in a loop that Windows runs by itself, such as the one of a menu
void window_keep_turning(Window *window, bool on);

// ---- parts.c

void window_list_parts(HWND handle, AccessibleParts *parts);
void window_use_part(Window *window, WPARAM part, LPARAM what);

#endif
