#include "ui/edit.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

constexpr wchar_t JOINER   = 0x200D;  // Makes one emoji of several
constexpr size_t  UNDO_MAX = 500'000; // Characters in all changes that are kept

// `removed` and then `inserted` characters follow. Undoing puts the first ones in place of the others
typedef struct EditChange {
    struct EditChange *next;
    size_t             at, removed, inserted;
    size_t             caret, anchor; // Before
    wchar_t            text[];
} EditChange;

// ---- Characters and words

// Accents, variants and skin colors, which belong to the character before them
static bool belongs_to_last(const Edit *edit, size_t at) {
    wchar_t c    = edit->text[at];
    WORD    type = 0;
    if (IS_LOW_SURROGATE(c)) {
        return IS_HIGH_SURROGATE(edit->text[at - 1]);
    }
    if (c == 0xD83C && at + 1 < edit->length) {
        return edit->text[at + 1] >= 0xDFFB && edit->text[at + 1] <= 0xDFFF;
    }
    return c == JOINER || (c >= 0xFE00 && c <= 0xFE0F) || edit->text[at - 1] == JOINER ||
           (c > 0x7F && GetStringTypeW(CT_CTYPE3, &c, 1, &type) && (type & C3_NONSPACING) != 0);
}

static size_t round_down(const Edit *edit, size_t at) {
    at = at < edit->length ? at : edit->length;
    while (at > 0 && at < edit->length && belongs_to_last(edit, at)) {
        at--;
    }
    return at;
}

static size_t next_character(const Edit *edit, size_t at) {
    do {
        at++;
    } while (at < edit->length && belongs_to_last(edit, at));
    return at < edit->length ? at : edit->length;
}

typedef enum { KIND_SPACE, KIND_BREAK, KIND_WORD, KIND_SIGN } Kind;

static Kind kind_at(const Edit *edit, size_t at) {
    wchar_t c = edit->text[at];
    if (c == L'\n') {
        return KIND_BREAK;
    }
    return c == L' ' || c == L'\t' || c == 0xA0 ? KIND_SPACE
           : IsCharAlphaNumericW(c) || c == L'_' || IS_HIGH_SURROGATE(c) || IS_LOW_SURROGATE(c) ||
                   (at > 0 && belongs_to_last(edit, at))
               ? KIND_WORD
               : KIND_SIGN;
}

// Where a step ends. Words end where the next one begins, as everywhere in Windows
static size_t step(const Edit *edit, size_t at, EditUnit unit, bool forward) {
    if (unit == EDIT_ALL) {
        return forward ? edit->length : 0;
    }
    if (unit == EDIT_CHARACTER) {
        return forward ? next_character(edit, at) : at > 0 ? round_down(edit, at - 1) : 0;
    }
    if (forward) {
        Kind kind = at < edit->length ? kind_at(edit, at) : KIND_SPACE;
        if (kind == KIND_BREAK) {
            return at + 1;
        }
        while (at < edit->length && kind != KIND_SPACE && kind_at(edit, at) == kind) {
            at++;
        }
        while (at < edit->length && kind_at(edit, at) == KIND_SPACE) {
            at++;
        }
    } else {
        while (at > 0 && kind_at(edit, at - 1) == KIND_SPACE) {
            at--;
        }
        Kind kind = at > 0 ? kind_at(edit, at - 1) : KIND_SPACE;
        if (kind == KIND_BREAK) {
            return at - 1;
        }
        while (at > 0 && kind_at(edit, at - 1) == kind) {
            at--;
        }
    }
    return round_down(edit, at);
}

// ---- Changes

static void free_changes(EditChange **first) {
    for (EditChange *change; (change = *first) != nullptr;) {
        *first = change->next;
        free(change);
    }
}

void edit_free(Edit *edit) {
    free_changes(&edit->undo);
    free_changes(&edit->redo);
    free(edit->text);
    *edit = (Edit){ .has_lines = edit->has_lines };
}

static bool reserve(Edit *edit, size_t length) {
    if (length <= edit->capacity) {
        return true;
    }
    size_t   capacity = length < 32 ? 32 : length + length / 2;
    wchar_t *text     = realloc(edit->text, capacity * sizeof(wchar_t));
    if (text != nullptr) {
        edit->text     = text;
        edit->capacity = capacity;
    }
    return text != nullptr;
}

// There is room
static void replace(Edit *edit, size_t at, size_t removed, const wchar_t *text, size_t inserted) {
    if (edit->length > at + removed) {
        memmove(edit->text + at + inserted, edit->text + at + removed, (edit->length - at - removed) * sizeof(wchar_t));
    }
    if (inserted > 0) {
        memcpy(edit->text + at, text, inserted * sizeof(wchar_t));
    }
    edit->length += inserted - removed;
    edit->caret = edit->anchor = at + inserted;
}

static void forget_oldest(Edit *edit) {
    size_t kept = 0;
    for (EditChange *change = edit->undo; change != nullptr; change = change->next) {
        kept += change->removed + change->inserted;
        if (kept > UNDO_MAX) {
            free_changes(&change->next);
            return;
        }
    }
}

// Whether what is typed can be added to the last change
static bool joins(const Edit *edit, size_t at, size_t removed) {
    const EditChange *last = edit->undo;
    return edit->is_typing && last != nullptr && removed == 0 && at == last->at + last->inserted;
}

static bool change(Edit *edit, size_t at, size_t removed, const wchar_t *text, size_t inserted) {
    if (!reserve(edit, edit->length - removed + inserted)) {
        return false;
    }
    bool        does_join = joins(edit, at, removed);
    EditChange *last      = does_join ? edit->undo : nullptr;
    size_t      before    = does_join ? last->removed + last->inserted : removed;
    EditChange *new       = realloc(last, sizeof(EditChange) + (before + inserted) * sizeof(wchar_t));
    if (new == nullptr) {
        return false;
    }
    if (!does_join) {
        *new = (EditChange){
            .next = edit->undo, .at = at, .removed = removed, .caret = edit->caret, .anchor = edit->anchor
        };
        if (removed > 0) {
            memcpy(new->text, edit->text + at, removed * sizeof(wchar_t));
        }
    }
    if (inserted > 0) {
        memcpy(new->text + before, text, inserted * sizeof(wchar_t));
    }
    new->inserted += inserted;
    edit->undo = new;
    free_changes(&edit->redo);
    forget_oldest(edit);
    replace(edit, at, removed, text, inserted);
    return true;
}

// Turns around the newest change of one list, which then belongs to the other
static bool turn(Edit *edit, EditChange **from, EditChange **to, bool is_undo) {
    EditChange *last = *from;
    if (last == nullptr || !reserve(edit, edit->length + last->removed + last->inserted)) {
        return false;
    }
    if (is_undo) {
        replace(edit, last->at, last->inserted, last->text, last->removed);
        edit->caret  = last->caret;
        edit->anchor = last->anchor;
    } else {
        replace(edit, last->at, last->removed, last->text + last->removed, last->inserted);
    }
    *from           = last->next;
    last->next      = *to;
    *to             = last;
    edit->is_typing = false;
    return true;
}

bool edit_undo(Edit *edit) {
    return turn(edit, &edit->undo, &edit->redo, true);
}

bool edit_redo(Edit *edit) {
    return turn(edit, &edit->redo, &edit->undo, false);
}

// ---- Text

// As the text has to be: \r\n and \r become \n, and what cannot be shown a space. Returns the new length
static size_t clean(wchar_t *out, const wchar_t *text, size_t length, bool has_lines) {
    size_t count = 0;
    for (size_t i = 0; i < length; i++) {
        wchar_t c = text[i];
        if (c == L'\r' && i + 1 < length && text[i + 1] == L'\n') {
            continue;
        }
        c            = c == L'\r' ? L'\n' : c;
        out[count++] = c >= L' ' || (has_lines && (c == L'\n' || c == L'\t')) ? c : L' ';
    }
    return count;
}

// Half a character at the end would be drawn as a box
static size_t clip(const wchar_t *text, size_t length, size_t max) {
    length = length < max ? length : max;
    return length > 0 && IS_HIGH_SURROGATE(text[length - 1]) ? length - 1 : length;
}

bool edit_set(Edit *edit, const wchar_t *text, size_t length) {
    length = length < 2 * EDIT_MAX ? length : 2 * EDIT_MAX; // \r\n becomes shorter
    if (!reserve(edit, length)) {
        return false;
    }
    free_changes(&edit->undo);
    free_changes(&edit->redo);
    edit->length = length > 0 ? clean(edit->text, text, length, edit->has_lines) : 0;
    edit->length = clip(edit->text, edit->length, EDIT_MAX);
    edit->caret = edit->anchor = edit->length;
    edit->is_typing            = false;
    return true;
}

bool edit_insert(Edit *edit, const wchar_t *text, size_t length) {
    size_t from, to;
    edit_selection(edit, &from, &to);
    size_t   room   = EDIT_MAX - (edit->length - (to - from));
    size_t   most   = length < 2 * EDIT_MAX ? length : 2 * EDIT_MAX;
    wchar_t *copy   = malloc((most + 1) * sizeof(wchar_t));
    bool     is_key = length <= 2; // A pasted text is a change of its own
    if (copy == nullptr) {
        return false;
    }
    length  = clip(copy, clean(copy, text, most, edit->has_lines), room);
    bool ok = length > 0 && change(edit, from, to - from, copy, length);
    free(copy);
    edit->is_typing = is_key;
    return ok;
}

bool edit_delete(Edit *edit, EditUnit unit, bool forward) {
    size_t from, to;
    edit_selection(edit, &from, &to);
    if (from == to) {
        size_t other = step(edit, edit->caret, unit, forward);
        from         = other < from ? other : from;
        to           = other > to ? other : to;
    }
    edit->is_typing = false;
    return from < to && change(edit, from, to - from, nullptr, 0);
}

// ---- The caret

void edit_selection(const Edit *edit, size_t *from, size_t *to) {
    bool forward = edit->anchor < edit->caret;
    *from        = forward ? edit->anchor : edit->caret;
    *to          = forward ? edit->caret : edit->anchor;
}

void edit_point(Edit *edit, size_t at, bool select) {
    edit->caret     = round_down(edit, at);
    edit->anchor    = select ? edit->anchor : edit->caret;
    edit->is_typing = false;
}

void edit_move(Edit *edit, EditUnit unit, bool forward, bool select) {
    size_t from, to;
    edit_selection(edit, &from, &to);
    if (from != to && !select && unit == EDIT_CHARACTER) {
        edit_point(edit, forward ? to : from, false);
    } else {
        edit_point(edit, step(edit, edit->caret, unit, forward), select);
    }
}

void edit_select_word(Edit *edit, size_t at) {
    at = round_down(edit, at);
    if (at == edit->length && at > 0) {
        at = round_down(edit, at - 1);
    }
    size_t from = at, to = at;
    if (edit->length > 0) {
        Kind kind = kind_at(edit, at);
        while (from > 0 && kind_at(edit, from - 1) == kind) {
            from--;
        }
        while (to < edit->length && kind_at(edit, to) == kind) {
            to++;
        }
    }
    edit_point(edit, from, false);
    edit_point(edit, to, true);
}

void edit_select_line(Edit *edit, size_t at) {
    size_t from = at < edit->length ? at : edit->length, to = from;
    while (from > 0 && edit->text[from - 1] != L'\n') {
        from--;
    }
    while (to < edit->length && edit->text[to] != L'\n') {
        to++;
    }
    edit_point(edit, from, false);
    edit_point(edit, to < edit->length ? to + 1 : to, true);
}

void edit_select_all(Edit *edit) {
    edit_point(edit, 0, false);
    edit_point(edit, edit->length, true);
}
