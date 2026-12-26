#include "gpu/shader.h"

#include <stdint.h>
#include <string.h>

// A file is a header, places of parts, and parts, each with a name and its size
constexpr size_t   HEADER_SIZE = 32, HASH_AT = 4, HASH_SIZE = 16, SIZE_AT = 24, COUNT_AT = 28;
constexpr size_t   PART_HEADER_SIZE = 8, PROGRAM_SIZE = 24; // The version, the size and a header for the code
constexpr uint32_t PARTS_MAX = 64, KIND_PIXEL = 0;

static uint32_t read(const uint8_t *file, size_t at) {
    uint32_t value;
    memcpy(&value, file + at, sizeof(value));
    return value;
}

static const char *find_mistake(const uint8_t *file, size_t size) {
    static const uint8_t NO_HASH[HASH_SIZE] = {};
    if (size < HEADER_SIZE || memcmp(file, "DXBC", 4) != 0) {
        return "it is no compiled shader";
    }
    if (read(file, SIZE_AT) != size) {
        return "it is not complete";
    }
    if (memcmp(file + HASH_AT, NO_HASH, HASH_SIZE) == 0) {
        return "it is not signed, because dxil.dll was not next to dxc.exe";
    }
    uint32_t count = read(file, COUNT_AT);
    if (count > PARTS_MAX || HEADER_SIZE + (size_t)count * 4 > size) {
        return "it is damaged";
    }
    for (uint32_t i = 0; i < count; i++) {
        size_t at = read(file, HEADER_SIZE + (size_t)i * 4);
        if (at > size - PART_HEADER_SIZE || read(file, at + 4) > size - PART_HEADER_SIZE - at) {
            return "it is damaged";
        }
        if (memcmp(file + at, "DXIL", 4) == 0) {
            return read(file, at + 4) < PROGRAM_SIZE                       ? "it is damaged"
                   : read(file, at + PART_HEADER_SIZE) >> 16 != KIND_PIXEL ? "it is not a pixel shader"
                                                                           : nullptr;
        }
    }
    return "it is not for Direct3D 12. Compile it with dxc.exe and the target ps_6_0";
}

bool shader_check(const void *file, size_t size, Error *error) {
    const char *mistake = find_mistake(file, size);
    return mistake == nullptr || error_set(error, "invalid", "load a shader", "%s", mistake);
}
