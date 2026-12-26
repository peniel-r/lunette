#include "platform/hash.h"

#include <windows.h>

#include <bcrypt.h>
#include <stdio.h>

void hash_begin(Hash *hash) {
    hash->hash = nullptr;
    if (BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hash->hash, nullptr, 0, nullptr, 0, 0) < 0) {
        hash->hash = nullptr;
    }
}

void hash_add(Hash *hash, const void *data, size_t size) {
    constexpr size_t PIECE = 1 << 30;
    for (size_t done = 0; done < size && hash->hash != nullptr;) {
        size_t piece = size - done < PIECE ? size - done : PIECE;
        if (BCryptHashData(hash->hash, (PUCHAR)data + done, (ULONG)piece, 0) < 0) {
            BCryptDestroyHash(hash->hash);
            hash->hash = nullptr;
        }
        done += piece;
    }
}

bool hash_end(Hash *hash, char text[static HASH_TEXT]) {
    UCHAR bytes[32];
    bool  ok = hash->hash != nullptr && BCryptFinishHash(hash->hash, bytes, sizeof(bytes), 0) >= 0;
    if (hash->hash != nullptr) {
        BCryptDestroyHash(hash->hash);
        hash->hash = nullptr;
    }
    text[0] = 0;
    for (size_t i = 0; i < sizeof(bytes) && ok; i++) {
        snprintf(text + 2 * i, 3, "%02x", bytes[i]);
    }
    return ok;
}
