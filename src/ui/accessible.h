// Tells screen readers what a window shows, with UI Automation. Costs nothing until one asks. Everything happens on the
// thread of the window. From brim, with items inside of lists and texts of any length.
#ifndef LUNETTE_ACCESSIBLE_H
#define LUNETTE_ACCESSIBLE_H

#include "base/wide.h"

#include <windows.h>

typedef enum {
    PART_TEXT,
    PART_BUTTON,
    PART_MENU,   // Opens one
    PART_SWITCH, // On or off, as a check box
    PART_CHECK,
    PART_CHOICE, // Opens a menu. Its text is what is chosen
    PART_SLIDER,
    PART_PROGRESS, // Has a value that the user cannot change
    PART_EDIT,     // Its text is the one of the user
    PART_LIST,     // Has items, as tabs
    PART_TABS,
    PART_ITEM,
    PART_TAB,
    PART_IMAGE,
} PartKind;

typedef struct {
    int      id;   // Above 0. Stays the same while the part does
    int      item; // Its number in a list or tabs, which come before it and have the same id. 0: not an item
    PartKind kind;
    bool     is_focused; // The one that keys go to
    bool     is_on;      // Or selected
    bool     is_disabled, is_password;
    double   value, least, most, step;
    int      count; // For an item, how many there are
    RECT     rect;  // The part of it that can be seen, in pixels of the client area
    WideText name, text;
} AccessiblePart;

typedef struct {
    AccessiblePart *items; // In reading order
    size_t          count, capacity;
    Arena           texts;
} AccessibleParts;

void accessible_add(AccessibleParts *parts, AccessiblePart part); // Copies the texts. Ignored without memory

typedef void (*AccessibleList)(HWND window, AccessibleParts *parts); // Fills an empty list

typedef struct Accessible Accessible; // Of one window. nullptr until something asks

// What a screen reader does is posted to the window as `message`, with the part as wParam and one of these as lParam
typedef enum {
    ACCESSIBLE_USE,
    ACCESSIBLE_FOCUS,
    ACCESSIBLE_SELECT, // An item
    ACCESSIBLE_SET,    // What accessible_number returns
    ACCESSIBLE_WRITE,  // What accessible_written returns
} AccessibleAction;

static_assert(sizeof(WPARAM) == 8);
static inline int accessible_id(WPARAM part) {
    return (int)(part & 0xFFFFFFFF);
}
static inline int accessible_item(WPARAM part) {
    return (int)(part >> 32);
}

// Handles WM_GETOBJECT
LRESULT accessible_answer(Accessible **accessible, AccessibleList list, UINT message, HWND window, WPARAM wparam,
                          LPARAM lparam);

// These accept nullptr
void     accessible_update(Accessible *accessible); // Call this after the window has changed
WideText accessible_written(const Accessible *accessible);
double   accessible_number(const Accessible *accessible);
void     accessible_close(Accessible **accessible); // Before the window is destroyed

#endif
