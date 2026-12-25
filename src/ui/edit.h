// Text that the user edits, without anything about windows or drawing. Positions count UTF-16 units, as Windows does,
// and never lie inside a character. Lines end with \n. From brim, with several lines and more than one step back.
#ifndef LUNETTE_EDIT_H
#define LUNETTE_EDIT_H

#include <stddef.h>

constexpr size_t EDIT_MAX = 100'000; // Every change lays out the whole text again

typedef struct {
    wchar_t           *text; // nullptr as long as it is empty
    size_t             length, capacity;
    size_t             caret, anchor; // What lies between them is selected
    bool               has_lines;     // Otherwise line breaks become spaces
    bool               is_typing;     // The next character belongs to the same change
    struct EditChange *undo, *redo;   // The newest first
} Edit;

typedef enum { EDIT_CHARACTER, EDIT_WORD, EDIT_ALL } EditUnit;

void edit_free(Edit *edit);
// Cuts what does not fit, and puts the caret at the end. Cannot be undone. False without memory: nothing has changed
[[nodiscard]] bool edit_set(Edit *edit, const wchar_t *text, size_t length);
void               edit_selection(const Edit *edit, size_t *from, size_t *to);

// With `select`, the anchor stays. Without it, a step by a character first goes to the end of what is selected
void edit_move(Edit *edit, EditUnit unit, bool forward, bool select);
void edit_point(Edit *edit, size_t at, bool select);
void edit_select_word(Edit *edit, size_t at);
void edit_select_line(Edit *edit, size_t at);
void edit_select_all(Edit *edit);

// These return whether the text has changed. The first two remove what is selected
bool edit_insert(Edit *edit, const wchar_t *text, size_t length); // As much as fits
bool edit_delete(Edit *edit, EditUnit unit, bool forward);
bool edit_undo(Edit *edit);
bool edit_redo(Edit *edit);

#endif
