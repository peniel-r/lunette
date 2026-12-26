// SHA-256, by Windows
#ifndef LUNETTE_HASH_H
#define LUNETTE_HASH_H

#include <stddef.h>

typedef struct {
    void *hash; // nullptr: something went wrong, and hash_end says so
} Hash;

constexpr size_t HASH_TEXT = 65; // With a zero

void hash_begin(Hash *hash);
void hash_add(Hash *hash, const void *data, size_t size);
// As 64 small hexadecimal digits. False if anything went wrong since the beginning
[[nodiscard]] bool hash_end(Hash *hash, char text[static HASH_TEXT]);

#endif
