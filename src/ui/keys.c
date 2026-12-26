#include "ui/keys.h"

enum { MORE = 128 };

static const char *const NAMES[KEY_COUNT] = {
    [0x01]        = "Escape",
    [0x02]        = "1",
    [0x03]        = "2",
    [0x04]        = "3",
    [0x05]        = "4",
    [0x06]        = "5",
    [0x07]        = "6",
    [0x08]        = "7",
    [0x09]        = "8",
    [0x0A]        = "9",
    [0x0B]        = "0",
    [0x0C]        = "Minus",
    [0x0D]        = "Equals",
    [0x0E]        = "Backspace",
    [0x0F]        = "Tab",
    [0x10]        = "Q",
    [0x11]        = "W",
    [0x12]        = "E",
    [0x13]        = "R",
    [0x14]        = "T",
    [0x15]        = "Y",
    [0x16]        = "U",
    [0x17]        = "I",
    [0x18]        = "O",
    [0x19]        = "P",
    [0x1A]        = "LeftBracket",
    [0x1B]        = "RightBracket",
    [0x1C]        = "Enter",
    [0x1D]        = "LeftCtrl",
    [0x1E]        = "A",
    [0x1F]        = "S",
    [0x20]        = "D",
    [0x21]        = "F",
    [0x22]        = "G",
    [0x23]        = "H",
    [0x24]        = "J",
    [0x25]        = "K",
    [0x26]        = "L",
    [0x27]        = "Semicolon",
    [0x28]        = "Quote",
    [0x29]        = "Backquote",
    [0x2A]        = "LeftShift",
    [0x2B]        = "Backslash",
    [0x2C]        = "Z",
    [0x2D]        = "X",
    [0x2E]        = "C",
    [0x2F]        = "V",
    [0x30]        = "B",
    [0x31]        = "N",
    [0x32]        = "M",
    [0x33]        = "Comma",
    [0x34]        = "Period",
    [0x35]        = "Slash",
    [0x36]        = "RightShift",
    [0x37]        = "NumMultiply",
    [0x38]        = "LeftAlt",
    [0x39]        = "Space",
    [0x3A]        = "CapsLock",
    [0x3B]        = "F1",
    [0x3C]        = "F2",
    [0x3D]        = "F3",
    [0x3E]        = "F4",
    [0x3F]        = "F5",
    [0x40]        = "F6",
    [0x41]        = "F7",
    [0x42]        = "F8",
    [0x43]        = "F9",
    [0x44]        = "F10",
    [0x45]        = "Pause",
    [0x46]        = "ScrollLock",
    [0x47]        = "Num7",
    [0x48]        = "Num8",
    [0x49]        = "Num9",
    [0x4A]        = "NumMinus",
    [0x4B]        = "Num4",
    [0x4C]        = "Num5",
    [0x4D]        = "Num6",
    [0x4E]        = "NumPlus",
    [0x4F]        = "Num1",
    [0x50]        = "Num2",
    [0x51]        = "Num3",
    [0x52]        = "Num0",
    [0x53]        = "NumPeriod",
    [0x56]        = "IntlBackslash", // Between the left Shift and Z in Europe
    [0x57]        = "F11",
    [0x58]        = "F12",
    [0x64]        = "F13",
    [0x65]        = "F14",
    [0x66]        = "F15",
    [0x67]        = "F16",
    [0x68]        = "F17",
    [0x69]        = "F18",
    [0x6A]        = "F19",
    [0x6B]        = "F20",
    [0x6C]        = "F21",
    [0x6D]        = "F22",
    [0x6E]        = "F23",
    [0x76]        = "F24",
    [MORE + 0x1C] = "NumEnter",
    [MORE + 0x1D] = "RightCtrl",
    [MORE + 0x35] = "NumDivide",
    [MORE + 0x37] = "PrintScreen",
    [MORE + 0x38] = "RightAlt",
    [MORE + 0x45] = "NumLock",
    [MORE + 0x47] = "Home",
    [MORE + 0x48] = "Up",
    [MORE + 0x49] = "PageUp",
    [MORE + 0x4B] = "Left",
    [MORE + 0x4D] = "Right",
    [MORE + 0x4F] = "End",
    [MORE + 0x50] = "Down",
    [MORE + 0x51] = "PageDown",
    [MORE + 0x52] = "Insert",
    [MORE + 0x53] = "Delete",
    [MORE + 0x5B] = "LeftWin",
    [MORE + 0x5C] = "RightWin",
    [MORE + 0x5D] = "Menu",
};

const char *key_name(int code) {
    return code >= 0 && code < KEY_COUNT ? NAMES[code] : nullptr;
}

int key_find(Text name) {
    for (int i = 0; i < KEY_COUNT; i++) {
        if (NAMES[i] != nullptr && text_equals(name, NAMES[i])) {
            return i;
        }
    }
    return -1;
}

int key_code_of(WPARAM key, LPARAM data) {
    UINT scan = (UINT)(data >> 16 & 0xFF);
    bool more = (data & 1 << 24) != 0;
    if (scan == 0) { // From a program that pretends to be a keyboard
        UINT both = MapVirtualKeyW((UINT)key, MAPVK_VK_TO_VSC_EX);
        scan      = both & 0xFF;
        more      = both >> 8 == 0xE0;
    }
    int code = (int)(scan & 0x7F) + (more ? MORE : 0);
    return NAMES[code] == nullptr && more ? code - MORE : code; // As the right Shift of some keyboards
}
