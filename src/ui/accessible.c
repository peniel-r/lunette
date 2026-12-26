#include "ui/accessible.h"

#include <uiautomation.h>

#include <stdlib.h>
#include <string.h>

constexpr size_t TEXTS_RESERVE = 64 << 20; // Of address space

// The window itself or one of its parts. It looks its part up each time, because the part may be gone.
typedef struct {
    IRawElementProviderSimple       simple;
    IRawElementProviderFragment     fragment;
    IRawElementProviderFragmentRoot root; // Only of the window
    IInvokeProvider                 invoke;
    IRangeValueProvider             range; // Of a slider or a progress bar
    IToggleProvider                 toggle;
    ISelectionItemProvider          option;
    ISelectionProvider              list;
    IExpandCollapseProvider         choice;
    IValueProvider                  value; // Of a text to edit
    volatile LONG                   references;
    Accessible                     *owner;
    int                             id, item; // id 0: the window
} Element;

struct Accessible {
    volatile LONG   references; // One of its own and one for each element
    HWND            window;     // nullptr once it is closed
    AccessibleList  list;
    UINT            message;
    Element        *root;            // nullptr once it is closed
    AccessibleParts parts, previous; // As of the last update and the one before. Empty after closing
    bool            updating;
    BSTR            written; // What it wants an edit to have
    double          number;  // Or a slider
};

// Loaded on first use: the library would take memory from everyone else
static struct {
    HMODULE                                         library;
    typeof(UiaReturnRawElementProvider)            *answer;
    typeof(UiaHostProviderFromHwnd)                *host;
    typeof(UiaClientsAreListening)                 *listening;
    typeof(UiaRaiseAutomationEvent)                *raise;
    typeof(UiaRaiseAutomationPropertyChangedEvent) *raise_property;
    typeof(UiaRaiseStructureChangedEvent)          *raise_structure;
    typeof(UiaDisconnectProvider)                  *disconnect;
} g_uia;

static bool load_library(void) {
    if (g_uia.library != nullptr) {
        return g_uia.disconnect != nullptr;
    }
    HMODULE library = LoadLibraryExW(L"uiautomationcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (library == nullptr) {
        return false;
    }
    // The same function type for all, because GetProcAddress knows none
#define LOAD(name) (typeof(name) *)(void (*)(void))GetProcAddress(library, #name)
    g_uia.library         = library;
    g_uia.answer          = LOAD(UiaReturnRawElementProvider);
    g_uia.host            = LOAD(UiaHostProviderFromHwnd);
    g_uia.listening       = LOAD(UiaClientsAreListening);
    g_uia.raise           = LOAD(UiaRaiseAutomationEvent);
    g_uia.raise_property  = LOAD(UiaRaiseAutomationPropertyChangedEvent);
    g_uia.raise_structure = LOAD(UiaRaiseStructureChangedEvent);
    g_uia.disconnect      = LOAD(UiaDisconnectProvider); // The newest one
#undef LOAD
    return g_uia.disconnect != nullptr;
}

static WideText copy_text(Arena *arena, WideText text) {
    wchar_t *copy = text.length > 0 ? arena_push(arena, text.length * sizeof(wchar_t), alignof(wchar_t)) : nullptr;
    if (copy == nullptr) {
        return (WideText){};
    }
    memcpy(copy, text.data, text.length * sizeof(wchar_t));
    return (WideText){ copy, text.length };
}

static bool same_text(WideText a, WideText b) {
    return a.length == b.length && (a.length == 0 || memcmp(a.data, b.data, a.length * sizeof(wchar_t)) == 0);
}

void accessible_add(AccessibleParts *parts, AccessiblePart part) {
    if (parts->count == parts->capacity) {
        size_t          capacity = parts->capacity > 0 ? parts->capacity * 2 : 64;
        AccessiblePart *items    = realloc(parts->items, capacity * sizeof(AccessiblePart));
        if (items == nullptr) {
            return;
        }
        parts->items    = items;
        parts->capacity = capacity;
    }
    part.name                    = copy_text(&parts->texts, part.name);
    part.text                    = copy_text(&parts->texts, part.text);
    parts->items[parts->count++] = part;
}

static void clear_parts(AccessibleParts *parts) {
    parts->count = 0;
    arena_reset(&parts->texts, 0);
}

// ---- Lifetime

static void free_parts(Accessible *accessible) {
    AccessibleParts *both[] = { &accessible->parts, &accessible->previous };
    for (int i = 0; i < 2; i++) {
        free(both[i]->items);
        arena_destroy(&both[i]->texts);
        *both[i] = (AccessibleParts){};
    }
    SysFreeString(accessible->written);
    accessible->written = nullptr;
}

static void release_owner(Accessible *accessible) {
    if (InterlockedDecrement(&accessible->references) == 0) {
        free_parts(accessible);
        free(accessible);
    }
}

static ULONG add_reference(Element *element) {
    return (ULONG)InterlockedIncrement(&element->references);
}

static ULONG release(Element *element) {
    LONG left = InterlockedDecrement(&element->references);
    if (left == 0) {
        release_owner(element->owner);
        free(element);
    }
    return (ULONG)left;
}

static Element *element_create(Accessible *owner, int id, int item);

static const AccessiblePart *find_part(const AccessibleParts *parts, int id, int item) {
    for (size_t i = 0; i < parts->count; i++) {
        if (parts->items[i].id == id && parts->items[i].item == item) {
            return &parts->items[i];
        }
    }
    return nullptr;
}

static const AccessiblePart *part_of(const Element *element) { // nullptr for the window and what is gone
    const Accessible *owner = element->owner;
    return element->id != 0 && owner->window != nullptr ? find_part(&owner->parts, element->id, element->item)
                                                        : nullptr;
}

static bool is_gone(const Element *element) {
    return element->owner->window == nullptr || (element->id != 0 && part_of(element) == nullptr);
}

// What can be done with a kind of part besides reading it
typedef enum {
    DO_INVOKE = 1,
    DO_RANGE  = 2,
    DO_TOGGLE = 4,
    DO_SELECT = 8,
    DO_EXPAND = 16,
    DO_VALUE  = 32,
    DO_LIST   = 64,
} Ability;

static bool can(const Element *element, Ability ability) {
    static const int ABILITIES[] = {
        [PART_TEXT] = 0,           [PART_BUTTON] = DO_INVOKE,  [PART_MENU] = DO_INVOKE,
        [PART_SWITCH] = DO_TOGGLE, [PART_CHECK] = DO_TOGGLE,   [PART_CHOICE] = DO_EXPAND | DO_VALUE,
        [PART_SLIDER] = DO_RANGE,  [PART_PROGRESS] = DO_RANGE, [PART_EDIT] = DO_VALUE,
        [PART_LIST] = DO_LIST,     [PART_TABS] = DO_LIST,      [PART_ITEM] = DO_SELECT | DO_INVOKE,
        [PART_TAB] = DO_SELECT,    [PART_IMAGE] = 0,
    };
    const AccessiblePart *part = part_of(element);
    return part != nullptr && (ABILITIES[part->kind] & ability) != 0;
}

static HRESULT query(Element *element, REFIID id, void **out) {
    static const GUID UNKNOWN  = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
    static const GUID SIMPLE   = { 0xd6dd68d1, 0x86fd, 0x4332, { 0x86, 0x66, 0x9a, 0xbe, 0xde, 0xa2, 0xd2, 0x4c } };
    static const GUID FRAGMENT = { 0xf7063da8, 0x8359, 0x439c, { 0x92, 0x97, 0xbb, 0xc5, 0x29, 0x9a, 0x7d, 0x87 } };
    static const GUID ROOT     = { 0x620ce2a5, 0xab8f, 0x40a9, { 0x86, 0xcb, 0xde, 0x3c, 0x75, 0x59, 0x9b, 0x58 } };
    static const GUID INVOKE   = { 0x54fcb24b, 0xe18e, 0x47a2, { 0xb4, 0xd3, 0xec, 0xcb, 0xe7, 0x75, 0x99, 0xa2 } };
    static const GUID RANGE    = { 0x36dc7aef, 0x33e6, 0x4691, { 0xaf, 0xe1, 0x2b, 0xe7, 0x27, 0x4b, 0x3d, 0x33 } };
    static const GUID TOGGLE   = { 0x56d00bd0, 0xc4f4, 0x433c, { 0xa8, 0x36, 0x1a, 0x52, 0xa5, 0x7e, 0x08, 0x92 } };
    static const GUID OPTION   = { 0x2acad808, 0xb2d4, 0x452d, { 0xa4, 0x07, 0x91, 0xff, 0x1a, 0xd1, 0x67, 0xb2 } };
    static const GUID CHOICE   = { 0xd847d3a5, 0xcab0, 0x4a98, { 0x8c, 0x32, 0xec, 0xb4, 0x5c, 0x59, 0xad, 0x24 } };
    static const GUID LIST     = { 0xfb8b03af, 0x3bdf, 0x48d4, { 0xbd, 0x36, 0x1a, 0x65, 0x79, 0x3b, 0xe1, 0x68 } };
    static const GUID VALUE    = { 0xc7935180, 0x6fb3, 0x4201, { 0xb1, 0x74, 0x7d, 0xf7, 0x3a, 0xdb, 0xf6, 0x4a } };
    *out                       = nullptr;
    if (IsEqualGUID(id, &UNKNOWN) || IsEqualGUID(id, &SIMPLE)) {
        *out = &element->simple;
    } else if (IsEqualGUID(id, &FRAGMENT)) {
        *out = &element->fragment;
    } else if (IsEqualGUID(id, &ROOT) && element->id == 0) {
        *out = &element->root;
    } else if (IsEqualGUID(id, &INVOKE) && can(element, DO_INVOKE)) {
        *out = &element->invoke;
    } else if (IsEqualGUID(id, &RANGE) && can(element, DO_RANGE)) {
        *out = &element->range;
    } else if (IsEqualGUID(id, &TOGGLE) && can(element, DO_TOGGLE)) {
        *out = &element->toggle;
    } else if (IsEqualGUID(id, &OPTION) && can(element, DO_SELECT)) {
        *out = &element->option;
    } else if (IsEqualGUID(id, &CHOICE) && can(element, DO_EXPAND)) {
        *out = &element->choice;
    } else if (IsEqualGUID(id, &LIST) && can(element, DO_LIST)) {
        *out = &element->list;
    } else if (IsEqualGUID(id, &VALUE) && can(element, DO_VALUE)) {
        *out = &element->value;
    } else {
        return E_NOINTERFACE;
    }
    add_reference(element);
    return S_OK;
}

// The element that an interface belongs to
#define ELEMENT(this, member) ((Element *)((char *)(this) - offsetof(Element, member)))

#define UNKNOWN(Interface, member)                                                                                     \
    static HRESULT STDMETHODCALLTYPE member##_query(Interface *this, REFIID id, void **out) {                          \
        return query(ELEMENT(this, member), id, out);                                                                  \
    }                                                                                                                  \
    static ULONG STDMETHODCALLTYPE member##_add(Interface *this) {                                                     \
        return add_reference(ELEMENT(this, member));                                                                   \
    }                                                                                                                  \
    static ULONG STDMETHODCALLTYPE member##_release(Interface *this) {                                                 \
        return release(ELEMENT(this, member));                                                                         \
    }

UNKNOWN(IRawElementProviderSimple, simple)
UNKNOWN(IRawElementProviderFragment, fragment)
UNKNOWN(IRawElementProviderFragmentRoot, root)
UNKNOWN(IInvokeProvider, invoke)
UNKNOWN(IRangeValueProvider, range)
UNKNOWN(IToggleProvider, toggle)
UNKNOWN(ISelectionItemProvider, option)
UNKNOWN(ISelectionProvider, list)
UNKNOWN(IExpandCollapseProvider, choice)
UNKNOWN(IValueProvider, value)

// ---- What an element is

static VARIANT text_variant(WideText text) {
    VARIANT value  = {};
    V_VT(&value)   = VT_BSTR;
    V_BSTR(&value) = SysAllocStringLen(text.data, (UINT)text.length);
    return value;
}

static VARIANT number_variant(double number) {
    VARIANT value = {};
    V_VT(&value)  = VT_R8;
    V_R8(&value)  = number;
    return value;
}

static HRESULT STDMETHODCALLTYPE simple_options(IRawElementProviderSimple *, enum ProviderOptions *out) {
    *out = ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading; // Calls arrive on our thread
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE simple_pattern(IRawElementProviderSimple *this, PATTERNID pattern, IUnknown **out) {
    Element *element = ELEMENT(this, simple);
    *out             = nullptr;
    if (is_gone(element)) {
        return (HRESULT)UIA_E_ELEMENTNOTAVAILABLE;
    }
    if (pattern == UIA_InvokePatternId && can(element, DO_INVOKE)) {
        *out = (IUnknown *)&element->invoke;
    } else if (pattern == UIA_RangeValuePatternId && can(element, DO_RANGE)) {
        *out = (IUnknown *)&element->range;
    } else if (pattern == UIA_TogglePatternId && can(element, DO_TOGGLE)) {
        *out = (IUnknown *)&element->toggle;
    } else if (pattern == UIA_SelectionItemPatternId && can(element, DO_SELECT)) {
        *out = (IUnknown *)&element->option;
    } else if (pattern == UIA_SelectionPatternId && can(element, DO_LIST)) {
        *out = (IUnknown *)&element->list;
    } else if (pattern == UIA_ExpandCollapsePatternId && can(element, DO_EXPAND)) {
        *out = (IUnknown *)&element->choice;
    } else if (pattern == UIA_ValuePatternId && can(element, DO_VALUE)) {
        *out = (IUnknown *)&element->value;
    }
    if (*out != nullptr) {
        add_reference(element);
    }
    return S_OK;
}

static bool is_focused(const Element *element, const AccessiblePart *part) {
    const AccessibleParts *parts   = &element->owner->parts;
    bool                   in_part = false;
    for (size_t i = 0; i < parts->count; i++) {
        in_part = in_part || parts->items[i].is_focused;
    }
    return GetFocus() == element->owner->window && (part != nullptr ? part->is_focused : !in_part);
}

static VARIANT int_variant(LONG number) {
    VARIANT value = {};
    V_VT(&value)  = VT_I4;
    V_I4(&value)  = number;
    return value;
}

static HRESULT STDMETHODCALLTYPE simple_property(IRawElementProviderSimple *this, PROPERTYID property, VARIANT *out) {
    static const LONG KINDS[] = {
        [PART_TEXT] = UIA_TextControlTypeId,      [PART_BUTTON] = UIA_ButtonControlTypeId,
        [PART_MENU]   = UIA_MenuItemControlTypeId,
        [PART_SWITCH] = UIA_ButtonControlTypeId, // As Windows' own switches
        [PART_CHECK] = UIA_CheckBoxControlTypeId, [PART_CHOICE] = UIA_ComboBoxControlTypeId,
        [PART_SLIDER] = UIA_SliderControlTypeId,  [PART_PROGRESS] = UIA_ProgressBarControlTypeId,
        [PART_EDIT] = UIA_EditControlTypeId,      [PART_LIST] = UIA_ListControlTypeId,
        [PART_TABS] = UIA_TabControlTypeId,       [PART_ITEM] = UIA_ListItemControlTypeId,
        [PART_TAB] = UIA_TabItemControlTypeId,    [PART_IMAGE] = UIA_ImageControlTypeId,
    };
    const Element        *element = ELEMENT(this, simple);
    const AccessiblePart *part    = part_of(element);
    bool                  answer  = false;
    *out                          = (VARIANT){}; // Means that there is nothing to say
    if (is_gone(element)) {
        return (HRESULT)UIA_E_ELEMENTNOTAVAILABLE;
    }
    if (part == nullptr && property != UIA_HasKeyboardFocusPropertyId &&
        property != UIA_IsKeyboardFocusablePropertyId) {
        return S_OK; // Windows knows the rest about a window
    }
    switch (property) {
        case UIA_ControlTypePropertyId:
            *out = int_variant(KINDS[part->kind]);
            return S_OK;
        case UIA_NamePropertyId:
            *out = text_variant(part->name);
            return S_OK;
        case UIA_PositionInSetPropertyId:
        case UIA_SizeOfSetPropertyId:
            if (part->item != 0) {
                *out = int_variant(property == UIA_PositionInSetPropertyId ? part->item : part->count);
            }
            return S_OK;
        case UIA_IsEnabledPropertyId:
            answer = !part->is_disabled;
            break;
        case UIA_IsPasswordPropertyId:
            answer = part->is_password;
            break;
        case UIA_IsKeyboardFocusablePropertyId:
            answer = part == nullptr || (part->kind != PART_TEXT && part->kind != PART_PROGRESS &&
                                         part->kind != PART_IMAGE && !part->is_disabled);
            break;
        case UIA_IsOffscreenPropertyId:
            answer = IsRectEmpty(&part->rect);
            break;
        case UIA_HasKeyboardFocusPropertyId:
            answer = is_focused(element, part);
            break;
        default:
            return S_OK;
    }
    V_VT(out)   = VT_BOOL;
    V_BOOL(out) = answer ? VARIANT_TRUE : VARIANT_FALSE;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE simple_host(IRawElementProviderSimple *this, IRawElementProviderSimple **out) {
    const Element *element = ELEMENT(this, simple);
    *out                   = nullptr;
    if (is_gone(element)) {
        return (HRESULT)UIA_E_ELEMENTNOTAVAILABLE;
    }
    return element->id == 0 ? g_uia.host(element->owner->window, out) : S_OK;
}

// ---- Where it is

static HRESULT give_part(Accessible *owner, const AccessiblePart *part, IRawElementProviderFragment **out) {
    Element *element = element_create(owner, part->id, part->item);
    *out             = element != nullptr ? &element->fragment : nullptr;
    return element != nullptr ? S_OK : E_OUTOFMEMORY;
}

static HRESULT give_root(const Accessible *owner, IRawElementProviderFragment **out) {
    add_reference(owner->root);
    *out = &owner->root->fragment;
    return S_OK;
}

// Whether a part lies directly in this one, or in the window with id 0
static bool lies_in(const AccessiblePart *part, int id) {
    return id == 0 ? part->item == 0 : part->id == id && part->item != 0;
}

// The next part from `index` in this direction with the same parent. nullptr: none
static const AccessiblePart *find_from(const AccessibleParts *parts, size_t index, bool forward, int parent) {
    for (; index < parts->count; index += forward ? 1 : SIZE_MAX) { // SIZE_MAX comes before 0
        if (lies_in(&parts->items[index], parent)) {
            return &parts->items[index];
        }
    }
    return nullptr;
}

static HRESULT STDMETHODCALLTYPE fragment_navigate(IRawElementProviderFragment *this, enum NavigateDirection direction,
                                                   IRawElementProviderFragment **out) {
    const Element         *element = ELEMENT(this, fragment);
    const AccessibleParts *parts   = &element->owner->parts;
    const AccessiblePart  *here = part_of(element), *found = nullptr;
    *out = nullptr;
    if (is_gone(element)) {
        return (HRESULT)UIA_E_ELEMENTNOTAVAILABLE;
    }
    if (direction == NavigateDirection_FirstChild || direction == NavigateDirection_LastChild) {
        bool forward = direction == NavigateDirection_FirstChild;
        found = element->item == 0 ? find_from(parts, forward ? 0 : parts->count - 1, forward, element->id) : nullptr;
    } else if (here != nullptr && direction == NavigateDirection_Parent) {
        if (here->item == 0) {
            return give_root(element->owner, out);
        }
        found = find_part(parts, here->id, 0);
    } else if (here != nullptr) {
        size_t index   = (size_t)(here - parts->items);
        bool   forward = direction == NavigateDirection_NextSibling;
        found          = find_from(parts, forward ? index + 1 : index - 1, forward, here->item == 0 ? 0 : here->id);
    }
    return found != nullptr ? give_part(element->owner, found, out) : S_OK;
}

static HRESULT STDMETHODCALLTYPE fragment_id(IRawElementProviderFragment *this, SAFEARRAY **out) {
    const Element *element = ELEMENT(this, fragment);
    int            ids[]   = { UiaAppendRuntimeId, element->id, element->item };
    *out                   = nullptr;
    if (element->id == 0) {
        return S_OK; // Windows knows that of a window
    }
    SAFEARRAY *array = SafeArrayCreateVector(VT_I4, 0, 3);
    if (array == nullptr) {
        return E_OUTOFMEMORY;
    }
    for (LONG i = 0; i < 3; i++) {
        SafeArrayPutElement(array, &i, &ids[i]);
    }
    *out = array;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE fragment_rect(IRawElementProviderFragment *this, struct UiaRect *out) {
    const Element *element = ELEMENT(this, fragment);
    *out                   = (struct UiaRect){};
    if (is_gone(element)) {
        return (HRESULT)UIA_E_ELEMENTNOTAVAILABLE;
    }
    if (element->id != 0) { // Windows knows that of a window
        RECT  rect   = part_of(element)->rect;
        POINT corner = { rect.left, rect.top };
        ClientToScreen(element->owner->window, &corner);
        *out = (struct UiaRect){ corner.x, corner.y, rect.right - rect.left, rect.bottom - rect.top };
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE fragment_embedded(IRawElementProviderFragment *, SAFEARRAY **out) {
    *out = nullptr;
    return S_OK;
}

// The window acts later, because the screen reader must not wait for it
static HRESULT ask(const Element *element, AccessibleAction what) {
    if (is_gone(element)) {
        return (HRESULT)UIA_E_ELEMENTNOTAVAILABLE;
    }
    const AccessiblePart *part = part_of(element);
    if (part != nullptr && part->is_disabled) {
        return (HRESULT)UIA_E_ELEMENTNOTENABLED;
    }
    WPARAM id = (WPARAM)element->item << 32 | (WPARAM)element->id;
    PostMessageW(element->owner->window, element->owner->message, id, (LPARAM)what);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE fragment_focus(IRawElementProviderFragment *this) {
    return ask(ELEMENT(this, fragment), ACCESSIBLE_FOCUS);
}

static HRESULT STDMETHODCALLTYPE fragment_root(IRawElementProviderFragment      *this,
                                               IRawElementProviderFragmentRoot **out) {
    const Element *element = ELEMENT(this, fragment);
    *out                   = nullptr;
    if (element->owner->root == nullptr) {
        return (HRESULT)UIA_E_ELEMENTNOTAVAILABLE;
    }
    add_reference(element->owner->root);
    *out = &element->owner->root->root;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE root_at(IRawElementProviderFragmentRoot *this, double x, double y,
                                         IRawElementProviderFragment **out) {
    const Element         *element = ELEMENT(this, root);
    const AccessibleParts *parts   = &element->owner->parts;
    const AccessiblePart  *found   = nullptr;
    POINT                  at      = { (LONG)x, (LONG)y };
    *out                           = nullptr;
    if (is_gone(element)) {
        return (HRESULT)UIA_E_ELEMENTNOTAVAILABLE;
    }
    ScreenToClient(element->owner->window, &at);
    for (size_t i = 0; i < parts->count; i++) {
        found = PtInRect(&parts->items[i].rect, at) ? &parts->items[i] : found; // Items come after their list
    }
    if (found != nullptr) {
        return give_part(element->owner, found, out);
    }
    return give_root(element->owner, out);
}

static HRESULT STDMETHODCALLTYPE root_focus(IRawElementProviderFragmentRoot *this, IRawElementProviderFragment **out) {
    const Element         *element = ELEMENT(this, root);
    const AccessibleParts *parts   = &element->owner->parts;
    *out                           = nullptr;
    if (is_gone(element)) {
        return (HRESULT)UIA_E_ELEMENTNOTAVAILABLE;
    }
    for (size_t i = 0; i < parts->count; i++) {
        if (parts->items[i].is_focused) {
            return give_part(element->owner, &parts->items[i], out);
        }
    }
    return S_OK; // The window itself
}

// ---- What can be done with it

static HRESULT STDMETHODCALLTYPE invoke_use(IInvokeProvider *this) {
    return ask(ELEMENT(this, invoke), ACCESSIBLE_USE);
}

static HRESULT STDMETHODCALLTYPE range_set(IRangeValueProvider *this, double value) {
    const Element        *element = ELEMENT(this, range);
    const AccessiblePart *part    = part_of(element);
    if (part == nullptr) {
        return (HRESULT)UIA_E_ELEMENTNOTAVAILABLE;
    }
    if (part->kind == PART_PROGRESS) {
        return (HRESULT)UIA_E_INVALIDOPERATION;
    }
    if (!(value >= part->least && value <= part->most)) {
        return E_INVALIDARG;
    }
    element->owner->number = value;
    return ask(element, ACCESSIBLE_SET);
}

static HRESULT STDMETHODCALLTYPE range_read_only(IRangeValueProvider *this, WINBOOL *out) {
    const AccessiblePart *part = part_of(ELEMENT(this, range));
    *out                       = part == nullptr || part->kind == PART_PROGRESS || part->is_disabled;
    return S_OK;
}

#define RANGE_NUMBER(name, value)                                                                                      \
    static HRESULT STDMETHODCALLTYPE range_##name(IRangeValueProvider *this, double *out) {                            \
        const AccessiblePart *part = part_of(ELEMENT(this, range));                                                    \
        *out                       = part != nullptr ? (value) : 0;                                                    \
        return part != nullptr ? S_OK : (HRESULT)UIA_E_ELEMENTNOTAVAILABLE;                                            \
    }

RANGE_NUMBER(get, part->value)
RANGE_NUMBER(maximum, part->most)
RANGE_NUMBER(minimum, part->least)
RANGE_NUMBER(small, part->step)
RANGE_NUMBER(large, (part->most - part->least) / 10)

static bool is_on(const Element *element) {
    const AccessiblePart *part = part_of(element);
    return part != nullptr && part->is_on;
}

static HRESULT STDMETHODCALLTYPE toggle_use(IToggleProvider *this) {
    return ask(ELEMENT(this, toggle), ACCESSIBLE_USE);
}

static HRESULT STDMETHODCALLTYPE toggle_state(IToggleProvider *this, enum ToggleState *out) {
    *out = is_on(ELEMENT(this, toggle)) ? ToggleState_On : ToggleState_Off;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE option_select(ISelectionItemProvider *this) {
    return ask(ELEMENT(this, option), ACCESSIBLE_SELECT);
}

static HRESULT STDMETHODCALLTYPE option_remove(ISelectionItemProvider *) {
    return (HRESULT)UIA_E_INVALIDOPERATION;
}

static HRESULT STDMETHODCALLTYPE option_state(ISelectionItemProvider *this, WINBOOL *out) {
    *out = is_on(ELEMENT(this, option));
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE option_container(ISelectionItemProvider *this, IRawElementProviderSimple **out) {
    const Element *element = ELEMENT(this, option);
    Element       *list    = is_gone(element) ? nullptr : element_create(element->owner, element->id, 0);
    *out                   = list != nullptr ? &list->simple : nullptr;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE list_selection(ISelectionProvider *this, SAFEARRAY **out) {
    const Element         *element  = ELEMENT(this, list);
    const AccessibleParts *parts    = &element->owner->parts;
    Element               *selected = nullptr;
    for (size_t i = 0; i < parts->count && selected == nullptr; i++) {
        if (parts->items[i].id == element->id && parts->items[i].item != 0 && parts->items[i].is_on) {
            selected = element_create(element->owner, element->id, parts->items[i].item);
        }
    }
    LONG first = 0;
    *out       = SafeArrayCreateVector(VT_UNKNOWN, 0, selected != nullptr ? 1 : 0);
    if (selected != nullptr) {
        if (*out != nullptr) {
            SafeArrayPutElement(*out, &first, &selected->simple); // Holds it
        }
        release(selected);
    }
    return *out != nullptr ? S_OK : E_OUTOFMEMORY;
}

static HRESULT STDMETHODCALLTYPE list_several(ISelectionProvider *, WINBOOL *out) {
    *out = FALSE;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE list_required(ISelectionProvider *this, WINBOOL *out) {
    const AccessiblePart *part = part_of(ELEMENT(this, list));
    *out                       = part != nullptr && part->kind == PART_TABS;
    return S_OK;
}

static HRESULT expand(const Element *element, bool on) {
    return is_on(element) != on ? ask(element, ACCESSIBLE_USE) : S_OK;
}

static HRESULT STDMETHODCALLTYPE choice_expand(IExpandCollapseProvider *this) {
    return expand(ELEMENT(this, choice), true);
}

static HRESULT STDMETHODCALLTYPE choice_collapse(IExpandCollapseProvider *this) {
    return expand(ELEMENT(this, choice), false);
}

static HRESULT STDMETHODCALLTYPE choice_state(IExpandCollapseProvider *this, enum ExpandCollapseState *out) {
    *out = is_on(ELEMENT(this, choice)) ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed;
    return S_OK;
}

static bool is_read_only(const AccessiblePart *part) {
    return part == nullptr || part->kind != PART_EDIT || part->is_disabled;
}

static HRESULT STDMETHODCALLTYPE value_set(IValueProvider *this, LPCWSTR text) {
    const Element *element = ELEMENT(this, value);
    Accessible    *owner   = element->owner;
    if (text == nullptr || is_gone(element)) {
        return text == nullptr ? E_INVALIDARG : (HRESULT)UIA_E_ELEMENTNOTAVAILABLE;
    }
    if (is_read_only(part_of(element))) {
        return (HRESULT)UIA_E_ELEMENTNOTENABLED;
    }
    SysFreeString(owner->written);
    owner->written = SysAllocString(text);
    return owner->written != nullptr ? ask(element, ACCESSIBLE_WRITE) : E_OUTOFMEMORY;
}

static HRESULT STDMETHODCALLTYPE value_get(IValueProvider *this, BSTR *out) {
    const AccessiblePart *part = part_of(ELEMENT(this, value));
    *out                       = nullptr;
    if (part == nullptr) {
        return (HRESULT)UIA_E_ELEMENTNOTAVAILABLE;
    }
    if (part->is_password) {
        return E_ACCESSDENIED; // As UI Automation asks for
    }
    *out = SysAllocStringLen(part->text.data, (UINT)part->text.length);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE value_read_only(IValueProvider *this, WINBOOL *out) {
    *out = is_read_only(part_of(ELEMENT(this, value)));
    return S_OK;
}

static Element *element_create(Accessible *owner, int id, int item) {
    static IToggleProviderVtbl         TOGGLE = { toggle_query, toggle_add, toggle_release, toggle_use, toggle_state };
    static ISelectionItemProviderVtbl  OPTION = { option_query,  option_add,    option_release, option_select,
                                                  option_select, option_remove, option_state,   option_container };
    static ISelectionProviderVtbl      LIST   = { list_query,     list_add,     list_release,
                                                  list_selection, list_several, list_required };
    static IExpandCollapseProviderVtbl CHOICE = { choice_query,  choice_add,      choice_release,
                                                  choice_expand, choice_collapse, choice_state };
    static IValueProviderVtbl VALUE = { value_query, value_add, value_release, value_set, value_get, value_read_only };
    static IRawElementProviderSimpleVtbl   SIMPLE   = { simple_query,   simple_add,      simple_release, simple_options,
                                                        simple_pattern, simple_property, simple_host };
    static IRawElementProviderFragmentVtbl FRAGMENT = { fragment_query,    fragment_add,   fragment_release,
                                                        fragment_navigate, fragment_id,    fragment_rect,
                                                        fragment_embedded, fragment_focus, fragment_root };
    static IRawElementProviderFragmentRootVtbl ROOT = { root_query, root_add, root_release, root_at, root_focus };
    static IInvokeProviderVtbl                 INVOKE = { invoke_query, invoke_add, invoke_release, invoke_use };
    static IRangeValueProviderVtbl RANGE = { range_query,     range_add,     range_release, range_set,   range_get,
                                             range_read_only, range_maximum, range_minimum, range_large, range_small };
    Element                       *element = calloc(1, sizeof(Element));
    if (element != nullptr) {
        *element = (Element){ .simple     = { &SIMPLE },
                              .fragment   = { &FRAGMENT },
                              .root       = { &ROOT },
                              .invoke     = { &INVOKE },
                              .range      = { &RANGE },
                              .toggle     = { &TOGGLE },
                              .option     = { &OPTION },
                              .list       = { &LIST },
                              .choice     = { &CHOICE },
                              .value      = { &VALUE },
                              .references = 1,
                              .owner      = owner,
                              .id         = id,
                              .item       = item };
        InterlockedIncrement(&owner->references);
    }
    return element;
}

// ---- The window's side

static Accessible *create(AccessibleList list, UINT message, HWND window) {
    Accessible *accessible = calloc(1, sizeof(Accessible));
    if (accessible == nullptr) {
        return nullptr;
    }
    *accessible = (Accessible){ .references = 1, .window = window, .list = list, .message = message };
    if (arena_create(&accessible->parts.texts, TEXTS_RESERVE) &&
        arena_create(&accessible->previous.texts, TEXTS_RESERVE)) {
        accessible->root = element_create(accessible, 0, 0);
    }
    if (accessible->root == nullptr) {
        release_owner(accessible);
        return nullptr;
    }
    list(window, &accessible->parts);
    return accessible;
}

LRESULT accessible_answer(Accessible **accessible, AccessibleList list, UINT message, HWND window, WPARAM wparam,
                          LPARAM lparam) {
    if ((DWORD)lparam == (DWORD)UiaRootObjectId && load_library()) {
        if (*accessible == nullptr) {
            *accessible = create(list, message, window);
        }
        if (*accessible != nullptr) {
            return g_uia.answer(window, wparam, lparam, &(*accessible)->root->simple);
        }
    }
    return DefWindowProcW(window, WM_GETOBJECT, wparam, lparam);
}

static void raise_change(Element *element, PROPERTYID property, VARIANT before, VARIANT after) {
    g_uia.raise_property(&element->simple, property, before, after);
    VariantClear(&before);
    VariantClear(&after);
}

static void raise_changes(Accessible *accessible, const AccessiblePart *old, const AccessiblePart *part) {
    bool same       = old != nullptr && old->kind == part->kind;
    bool is_renamed = same && !same_text(old->name, part->name);
    bool is_moved   = same && old->value != part->value;
    bool is_turned  = same && old->is_on != part->is_on;
    bool is_written = same && !part->is_password && !same_text(old->text, part->text);
    bool is_enabled = same && old->is_disabled != part->is_disabled;
    bool is_focused = part->is_focused && (old == nullptr || !old->is_focused);
    if (!is_renamed && !is_moved && !is_turned && !is_written && !is_enabled && !is_focused) {
        return;
    }
    Element *element = element_create(accessible, part->id, part->item);
    if (element == nullptr) {
        return;
    }
    if (is_renamed) {
        raise_change(element, UIA_NamePropertyId, text_variant(old->name), text_variant(part->name));
    }
    if (is_moved) {
        raise_change(element, UIA_RangeValueValuePropertyId, number_variant(old->value), number_variant(part->value));
    }
    if (is_enabled) {
        VARIANT before = { .vt = VT_BOOL, .boolVal = old->is_disabled ? VARIANT_FALSE : VARIANT_TRUE };
        VARIANT after  = { .vt = VT_BOOL, .boolVal = part->is_disabled ? VARIANT_FALSE : VARIANT_TRUE };
        raise_change(element, UIA_IsEnabledPropertyId, before, after);
    }
    if (is_turned && can(element, DO_SELECT)) {
        if (part->is_on) {
            g_uia.raise(&element->simple, UIA_SelectionItem_ElementSelectedEventId);
        }
    } else if (is_turned) { // Off and collapsed are 0, on and expanded 1
        raise_change(element,
                     part->kind == PART_CHOICE ? UIA_ExpandCollapseExpandCollapseStatePropertyId
                                               : UIA_ToggleToggleStatePropertyId,
                     int_variant(old->is_on), int_variant(part->is_on));
    }
    if (is_written) {
        raise_change(element, UIA_ValueValuePropertyId, text_variant(old->text), text_variant(part->text));
    }
    if (is_focused) {
        g_uia.raise(&element->simple, UIA_AutomationFocusChangedEventId);
    }
    release(element);
}

static bool same_parts(const AccessibleParts *a, const AccessibleParts *b) {
    bool same = a->count == b->count;
    for (size_t i = 0; same && i < a->count; i++) {
        same = a->items[i].id == b->items[i].id && a->items[i].item == b->items[i].item &&
               a->items[i].kind == b->items[i].kind;
    }
    return same;
}

void accessible_update(Accessible *accessible) {
    if (accessible == nullptr || accessible->updating) {
        return;
    }
    AccessibleParts parts = accessible->previous;
    accessible->previous  = accessible->parts;
    clear_parts(&parts);
    accessible->list(accessible->window, &parts);
    accessible->parts = parts;
    if (!g_uia.listening()) {
        return;
    }
    // Windows may hand us messages meanwhile, even one that closes this
    InterlockedIncrement(&accessible->references);
    accessible->updating = true;
    if (!same_parts(&accessible->previous, &parts)) {
        g_uia.raise_structure(&accessible->root->simple, StructureChangeType_ChildrenInvalidated, nullptr, 0);
    }
    for (size_t i = 0; accessible->window != nullptr && i < parts.count; i++) {
        const AccessiblePart *part = &parts.items[i];
        raise_changes(accessible, find_part(&accessible->previous, part->id, part->item), part);
    }
    accessible->updating = false;
    if (accessible->window == nullptr) {
        free_parts(accessible);
    }
    release_owner(accessible);
}

WideText accessible_written(const Accessible *accessible) {
    return accessible != nullptr && accessible->written != nullptr
               ? (WideText){ accessible->written, SysStringLen(accessible->written) }
               : (WideText){};
}

double accessible_number(const Accessible *accessible) {
    return accessible != nullptr ? accessible->number : 0;
}

void accessible_close(Accessible **slot) {
    Accessible *accessible = *slot;
    if (accessible != nullptr) {
        Element *root      = accessible->root;
        *slot              = nullptr;
        accessible->window = nullptr;
        accessible->root   = nullptr;
        g_uia.disconnect(&root->simple); // Screen readers let go of it
        release(root);
        if (!accessible->updating) {
            free_parts(accessible); // Now, because a screen reader may keep its elements for long
        }
        release_owner(accessible);
    }
}
