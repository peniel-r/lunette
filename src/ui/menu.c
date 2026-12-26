// Menus are those of Windows, which know the keyboard and screen readers already. Only the bar at the top of a window
// is ours
#include "ui/ui.h"

constexpr int    DEPTH_MAX = 8;
constexpr size_t ITEMS_MAX = 1'000; // In a menu with all in it

// ---- Keys

static const struct {
    const char *name;
    WORD        key;
} KEYS[] = {
    { "Enter", VK_RETURN },    { "Escape", VK_ESCAPE }, { "Delete", VK_DELETE }, { "Insert", VK_INSERT },
    { "Backspace", VK_BACK },  { "Home", VK_HOME },     { "End", VK_END },       { "PageUp", VK_PRIOR },
    { "PageDown", VK_NEXT },   { "Left", VK_LEFT },     { "Right", VK_RIGHT },   { "Up", VK_UP },
    { "Down", VK_DOWN },       { "Space", VK_SPACE },   { "Plus", VK_OEM_PLUS }, { "Minus", VK_OEM_MINUS },
    { "Comma", VK_OEM_COMMA }, { ".", VK_OEM_PERIOD },
};

static WORD find_key(Text name) {
    char c = name.length > 0 ? name.data[0] : 0;
    if (name.length == 1 && ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
        return (WORD)c;
    }
    if (c == 'F' && (name.length == 2 || name.length == 3)) {
        int number = 0;
        for (size_t i = 1; i < name.length; i++) {
            number = name.data[i] >= '0' && name.data[i] <= '9' ? number * 10 + name.data[i] - '0' : 99;
        }
        return number >= 1 && number <= 24 ? (WORD)(VK_F1 + number - 1) : 0;
    }
    for (size_t i = 0; i < sizeof(KEYS) / sizeof(KEYS[0]); i++) {
        if (text_equals(name, KEYS[i].name)) {
            return KEYS[i].key;
        }
    }
    return 0;
}

// "Ctrl+Shift+S"
static bool read_key(Text text, MenuItem *item) {
    Text rest = text;
    while (rest.length > 0) {
        Text part = text_cut(&rest, '+');
        if (rest.length == 0) {
            item->key = find_key(part);
        } else if (text_equals(part, "Ctrl")) {
            item->needs_control = true;
        } else if (text_equals(part, "Shift")) {
            item->needs_shift = true;
        } else if (text_equals(part, "Alt")) {
            item->needs_alt = true;
        } else {
            return false;
        }
    }
    // Others would keep the user from writing or from moving between controls
    bool is_alone = (item->key >= VK_F1 && item->key <= VK_F24) || item->key == VK_DELETE || item->key == VK_INSERT;
    return item->key != 0 && (item->needs_control || item->needs_alt || is_alone);
}

// ---- Life

void menu_free(App *app, Menu *menu) {
    if (menu == nullptr || --menu->users > 0) {
        return;
    }
    for (size_t i = 0; i < menu->count; i++) {
        wide_text_free(app, &menu->items[i].text);
        wide_text_free(app, &menu->items[i].key_text);
        callback_release(app, menu->items[i].on_click);
        menu_free(app, menu->items[i].inside);
    }
    app_free(app, menu->items, menu->count * sizeof(MenuItem));
    app_free(app, menu, sizeof(*menu));
}

static Menu *create(App *app, const Value *items, Error *error, int depth) {
    enum { TEXT, KEY, ON_CLICK, DISABLED, CHECKED, ITEMS };
    Menu  *menu  = depth < DEPTH_MAX ? app_allocate(app, sizeof(*menu)) : nullptr;
    size_t count = items->list.count;
    if (menu == nullptr) {
        error_set(error, "no_memory", "menu", "no memory for a menu, or too many in each other");
        return nullptr;
    }
    menu->users = 1;
    menu->items = app_allocate(app, count * sizeof(MenuItem));
    menu->count = menu->items != nullptr ? count : 0;
    bool ok     = menu->items != nullptr || error_set(error, "no_memory", "menu", "no memory for a menu");
    for (size_t i = 0; i < count && ok; i++) {
        const Value *fields = items->list.items[i].list.items;
        MenuItem    *item   = &menu->items[i];
        *item = (MenuItem){ .on_click    = fields[ON_CLICK].kind == VALUE_FUNCTION ? fields[ON_CLICK].callback : 0,
                            .is_disabled = fields[DISABLED].kind == VALUE_BOOLEAN && fields[DISABLED].boolean,
                            .is_checked  = fields[CHECKED].kind == VALUE_BOOLEAN && fields[CHECKED].boolean };
        if (fields[TEXT].kind == VALUE_TEXT && !wide_text_set(app, &item->text, fields[TEXT].text)) {
            ok = error_set(error, "no_memory", "menu", "no memory for a menu");
        } else if (fields[KEY].kind == VALUE_TEXT) {
            Text key = fields[KEY].text;
            ok       = read_key(key, item) && wide_text_set(app, &item->key_text, key);
            if (!ok) {
                error_set(error, "invalid", "menu", "'%.*s' is no key for a menu. It must be like 'Ctrl+S' or 'F5'",
                          (int)(key.length < 40 ? key.length : 40), key.data);
            }
        }
        if (ok && fields[ITEMS].kind == VALUE_LIST) {
            item->inside = create(app, &fields[ITEMS], error, depth + 1);
            ok           = item->inside != nullptr;
        }
    }
    if (!ok) {
        menu_free(app, menu);
        return nullptr;
    }
    return menu;
}

Menu *menu_create(App *app, const Value *items, Error *error) {
    return create(app, items, error, 0);
}

bool menu_key(App *app, const Menu *menu, WPARAM key, bool control, bool shift, bool alt) {
    for (size_t i = 0; i < menu->count; i++) {
        const MenuItem *item = &menu->items[i];
        if (item->is_disabled) {
            continue;
        }
        if (item->key == key && key != 0 && item->needs_control == control && item->needs_shift == shift &&
            item->needs_alt == alt) {
            event_post(app, item->on_click, &(Value){});
            return true;
        }
        if (item->inside != nullptr && menu_key(app, item->inside, key, control, shift, alt)) {
            return true;
        }
    }
    return false;
}

// ---- Showing

// The numbers that Windows returns belong to these
typedef struct {
    Callback clicks[ITEMS_MAX];
    size_t   count;
} Commands;

// In a menu of Windows, & marks a letter and a tab the key. False without room
static bool copy_label(wchar_t *out, size_t room, WideText text, WideText key) {
    size_t length = 0;
    for (size_t i = 0; i < text.length && length + 3 < room; i++) {
        if (text.data[i] == L'&') {
            out[length++] = L'&';
        }
        out[length++] = text.data[i] < L' ' ? L' ' : text.data[i];
    }
    if (key.length > 0 && length + key.length + 2 < room) {
        out[length++] = L'\t';
        for (size_t i = 0; i < key.length; i++) {
            out[length++] = key.data[i];
        }
    }
    out[length] = 0;
    return length > 0;
}

static HMENU build(const Menu *menu, Commands *commands) {
    HMENU built = CreatePopupMenu();
    for (size_t i = 0; built != nullptr && i < menu->count; i++) {
        const MenuItem *item = &menu->items[i];
        wchar_t         label[300];
        UINT flags = (item->is_disabled ? MF_GRAYED : MF_ENABLED) | (item->is_checked ? MF_CHECKED : MF_UNCHECKED);
        if (!copy_label(label, sizeof(label) / sizeof(label[0]), item->text, item->key_text)) {
            AppendMenuW(built, MF_SEPARATOR, 0, nullptr);
        } else if (item->inside != nullptr) {
            HMENU inside = build(item->inside, commands);
            if (inside != nullptr && !AppendMenuW(built, flags | MF_POPUP, (UINT_PTR)inside, label)) {
                DestroyMenu(inside);
            }
        } else if (commands->count < ITEMS_MAX) {
            commands->clicks[commands->count++] = item->on_click;
            AppendMenuW(built, flags | MF_STRING, commands->count, label);
        }
    }
    return built;
}

// Which one was chosen, from 1
static size_t track(Window *window, HMENU menu, POINT at) {
    UINT flags = TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN | TPM_TOPALIGN;
    window_keep_turning(window, true);
    int chosen = TrackPopupMenuEx(menu, flags, (int)at.x, (int)at.y, window->handle, nullptr);
    window_keep_turning(window, false);
    return chosen > 0 ? (size_t)chosen : 0;
}

void menu_show(Window *window, Menu *menu, POINT at) {
    App      *app      = window->ui->app;
    Commands *commands = calloc(1, sizeof(*commands));
    HMENU     built    = commands != nullptr ? build(menu, commands) : nullptr;
    menu->users++; // A script can replace it meanwhile, and its callbacks would belong to other functions then
    if (built != nullptr) {
        size_t chosen = track(window, built, at);
        if (chosen > 0) {
            event_post(app, commands->clicks[chosen - 1], &(Value){});
        }
        DestroyMenu(built);
    }
    menu_free(app, menu);
    free(commands);
}

size_t menu_choose(Window *window, const Strings *items, size_t selected, POINT at) {
    HMENU  menu   = CreatePopupMenu();
    size_t chosen = 0;
    for (size_t i = 0; menu != nullptr && i < items->count; i++) {
        wchar_t label[300];
        if (!copy_label(label, sizeof(label) / sizeof(label[0]), strings_at(items, i), (WideText){})) {
            wcscpy(label, L" "); // Otherwise it would be a line
        }
        AppendMenuW(menu, MF_STRING, i + 1, label);
    }
    if (menu != nullptr) {
        if (selected > 0) {
            CheckMenuRadioItem(menu, 1, (UINT)items->count, (UINT)selected, MF_BYCOMMAND);
        }
        chosen = track(window, menu, at);
        DestroyMenu(menu);
    }
    return chosen;
}
