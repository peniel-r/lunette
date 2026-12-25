// Editing text, compared with a slow and simple model where it can be
#include "test.h"
#include "ui/edit.h"

#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static bool is(const Edit *edit, const wchar_t *text, size_t caret, size_t anchor) {
    return edit->length == wcslen(text) && (edit->length == 0 || wmemcmp(edit->text, text, edit->length) == 0) &&
           edit->caret == caret && edit->anchor == anchor;
}

static bool insert(Edit *edit, const wchar_t *text) {
    return edit_insert(edit, text, wcslen(text));
}

static void check_typing(void) {
    Edit edit = {};
    bool ok   = is(&edit, L"", 0, 0) && !edit_undo(&edit) && !edit_redo(&edit) && !edit_delete(&edit, EDIT_WORD, true);
    edit_move(&edit, EDIT_WORD, true, false);
    edit_move(&edit, EDIT_CHARACTER, false, true);
    edit_select_word(&edit, 5);
    edit_select_line(&edit, 5);
    check(ok && is(&edit, L"", 0, 0), "an empty text", "it does something");

    ok = insert(&edit, L"a") && insert(&edit, L"b") && insert(&edit, L"c") && is(&edit, L"abc", 3, 3);
    edit_move(&edit, EDIT_CHARACTER, false, false);
    ok = ok && insert(&edit, L"x") && is(&edit, L"abxc", 3, 3);
    ok = ok && edit_undo(&edit) && is(&edit, L"abc", 2, 2) && edit_undo(&edit) && is(&edit, L"", 0, 0);
    ok = ok && edit_redo(&edit) && is(&edit, L"abc", 3, 3) && edit_redo(&edit) && is(&edit, L"abxc", 3, 3);
    check(ok && !edit_redo(&edit), "what is typed is undone together", "it is not");
    edit_undo(&edit);
    insert(&edit, L"y");
    check(!edit_redo(&edit), "a change ends what can be redone", "it does not");

    ok = edit_set(&edit, L"one two", 7);
    edit_point(&edit, 4, false);
    edit_point(&edit, 7, true);
    ok = ok && insert(&edit, L"2") && is(&edit, L"one 2", 5, 5) && edit_undo(&edit) && is(&edit, L"one two", 7, 4);
    check(ok, "typing replaces what is selected", "it does not");
    ok             = edit_set(&edit, L"a\r\nb\rc\td", 8) && is(&edit, L"a b c d", 7, 7);
    edit.has_lines = true;
    ok             = ok && edit_set(&edit, L"a\r\nb\rc\td\1", 9) && is(&edit, L"a\nb\nc\td ", 8, 8);
    check(ok, "line breaks", "they are wrong");
    edit_free(&edit);
}

static void check_moving(void) {
    // An accent, an emoji of two units, one with a skin color, and one that is joined of three
    static const wchar_t TEXT[]  = L"e\x301\xD83D\xDE00\xD83D\xDC4D\xD83C\xDFFD\xD83D\xDC68\x200D\xD83D\xDC69!";
    static const size_t  STOPS[] = { 0, 2, 4, 8, 13, 14 };
    Edit                 edit    = {};
    bool                 ok      = edit_set(&edit, TEXT, wcslen(TEXT));
    for (int i = 5; i-- > 0;) {
        edit_move(&edit, EDIT_CHARACTER, false, false);
        ok = ok && edit.caret == STOPS[i];
    }
    for (int i = 1; i < 6; i++) {
        edit_move(&edit, EDIT_CHARACTER, true, false);
        ok = ok && edit.caret == STOPS[i];
    }
    check(ok, "characters of several units stay whole", "they do not");
    edit.has_lines = true;
    ok             = edit_set(&edit, L"one  two.\n\nthree", 16);
    edit_point(&edit, 0, false);
    static const size_t WORDS[] = { 5, 8, 9, 10, 11, 16, 16 };
    for (size_t i = 0; i < 7; i++) {
        edit_move(&edit, EDIT_WORD, true, false);
        ok = ok && edit.caret == WORDS[i];
    }
    static const size_t BACK[] = { 11, 10, 9, 8, 5, 0, 0 };
    for (size_t i = 0; i < 7; i++) {
        edit_move(&edit, EDIT_WORD, false, false);
        ok = ok && edit.caret == BACK[i];
    }
    check(ok, "words", "a step ends elsewhere");
    edit_select_word(&edit, 6);
    ok = edit.anchor == 5 && edit.caret == 8;
    edit_select_line(&edit, 3);
    ok = ok && edit.anchor == 0 && edit.caret == 10;
    edit_move(&edit, EDIT_CHARACTER, false, false);
    ok = ok && edit.anchor == 0 && edit.caret == 0;
    check(ok, "selecting words and lines", "it is wrong");
    edit_free(&edit);
}

static void check_limits(void) {
    size_t   length = 3 * EDIT_MAX;
    wchar_t *text   = malloc(length * sizeof(wchar_t));
    Edit     edit   = {};
    if (text == nullptr) {
        check(false, "limits", "no memory");
        return;
    }
    wmemset(text, L'x', length);
    text[EDIT_MAX - 1] = 0xD83D;
    text[EDIT_MAX]     = 0xDE00;
    check(edit_set(&edit, text, length) && edit.length == EDIT_MAX - 1, "a text is cut between two characters", "no");
    bool ok = insert(&edit, L"a") && edit.length == EDIT_MAX && !insert(&edit, L"b") && edit.length == EDIT_MAX;
    edit_select_all(&edit);
    ok = ok && edit_insert(&edit, text, length) && edit.length == EDIT_MAX - 1;
    check(ok, "a full text takes no more", "it does");
    for (int i = 0; i < 20; i++) { // More than undo keeps
        edit_select_all(&edit);
        ok = edit_insert(&edit, text, 90'000) && ok;
    }
    int steps = 0;
    while (edit_undo(&edit)) {
        steps++;
    }
    check(ok && steps > 1 && steps < 5, "undo forgets the oldest changes", "it does not");
    edit_free(&edit);
    free(text);
}

// Anything at random. The text before each change is kept to compare it with what undo gives
static void check_random(void) {
    enum { STEPS = 20'000, KEPT = 64 };
    static const wchar_t *const TEXTS[] = {
        L"a", L" ", L"word ", L"\n", L"\xD83D\xDE00", L"e\x301", L"long text\nof lines"
    };
    Edit edit = { .has_lines = true };
    bool ok   = true;
    srand(5);
    for (int i = 0; i < STEPS && ok; i++) {
        size_t   length = edit.length;
        wchar_t *before = malloc((length + 1) * sizeof(wchar_t));
        if (before == nullptr) {
            return;
        }
        if (length > 0) {
            wmemcpy(before, edit.text, length);
        }
        bool changed   = false;
        edit.is_typing = false; // Each change alone
        switch (rand() % 7) {
            case 0:
            case 1:
                changed = insert(&edit, TEXTS[rand() % 7]);
                break;
            case 2:
                changed = edit_delete(&edit, rand() % 8 == 0 ? EDIT_ALL : (EditUnit)(rand() % 2), rand() % 2);
                break;
            case 3:
                edit_move(&edit, (EditUnit)(rand() % 3), rand() % 2, rand() % 2);
                break;
            case 4:
                edit_point(&edit, (size_t)(rand() % 200), rand() % 2);
                break;
            case 5:
                edit_undo(&edit);
                break;
            default:
                edit_redo(&edit);
                break;
        }
        ok = edit.caret <= edit.length && edit.anchor <= edit.length;
        if (changed && ok) {
            size_t   after = edit.length;
            wchar_t *copy  = malloc((after + 1) * sizeof(wchar_t));
            if (copy != nullptr) {
                wmemcpy(copy, edit.text, after);
                ok = edit_undo(&edit) && edit.length == length && wmemcmp(edit.text, before, length) == 0;
                ok = ok && edit_redo(&edit) && edit.length == after && wmemcmp(edit.text, copy, after) == 0;
                free(copy);
            }
        }
        free(before);
    }
    check(ok, "20,000 random steps keep it whole, and undo and redo match", "they do not");
    edit_free(&edit);
}

int main(void) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    check_typing();
    check_moving();
    check_limits();
    check_random();
    return test_end();
}
