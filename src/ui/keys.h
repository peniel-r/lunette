// Names of keys. They are named by their place, after what is there on a keyboard of the USA, so that W, A, S and D are
// next to each other everywhere
#ifndef LUNETTE_KEYS_H
#define LUNETTE_KEYS_H

#include "base/text.h"

#include <windows.h>

constexpr int KEY_COUNT = 256; // 0 to 127, and 128 more for those that Windows calls extended

const char *key_name(int code);                   // nullptr: none
int         key_find(Text name);                  // -1: none
int         key_code_of(WPARAM key, LPARAM data); // From WM_KEYDOWN and WM_KEYUP

#endif
