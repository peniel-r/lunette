// Reads WAV, MP3, AAC, FLAC and WMA with the codecs of Windows, and turns every sound into what the mixer wants. On any
// thread, but one decoder only on the one that opened it
#ifndef LUNETTE_DECODE_AUDIO_H
#define LUNETTE_DECODE_AUDIO_H

#include "base/error.h"

#include <stddef.h>
#include <stdint.h>

constexpr int SOURCE_CHANNELS_MAX = 8, SOURCE_RATE_MIN = 4'000, SOURCE_RATE_MAX = 384'000;

typedef struct Decoder Decoder;

// Copies the file. nullptr with an error if it is no sound
[[nodiscard]] Decoder *decoder_open(const void *file, size_t size, Error *error);
void                   decoder_close(Decoder *decoder);
double                 decoder_seconds(const Decoder *decoder); // As the file says. 0 if it does not
// Up to `frames` with two samples each. Fewer only at the end, or where the file is damaged
size_t decoder_read(Decoder *decoder, float *out, size_t frames);

#endif
