#define COBJMACROS
#include "audio/decode.h"
#include "audio/mixer.h"

#include <SDL3/SDL_audio.h>
#include <windows.h>

#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <shlwapi.h>
#include <stdlib.h>

struct Decoder {
    IMFSourceReader *reader;
    SDL_AudioStream *converter;
    double           seconds;
    bool             is_over, has_com;
};

// ---- Loaded with the first sound, since most programs have none

static struct {
    HRESULT(WINAPI *start)(ULONG, DWORD);
    HRESULT(WINAPI *stop)(void);
    HRESULT(WINAPI *create_type)(IMFMediaType **);
    HRESULT(WINAPI *wrap_stream)(IStream *, IMFByteStream **);
    HRESULT(WINAPI *create_reader)(IMFByteStream *, IMFAttributes *, IMFSourceReader **);
    bool is_ready;
} g_windows;

static BOOL CALLBACK load(INIT_ONCE *, void *, void **) {
    HMODULE platform = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HMODULE reader   = LoadLibraryExW(L"mfreadwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (platform != nullptr && reader != nullptr) {
        g_windows.start       = (typeof(g_windows.start))(void *)GetProcAddress(platform, "MFStartup");
        g_windows.stop        = (typeof(g_windows.stop))(void *)GetProcAddress(platform, "MFShutdown");
        g_windows.create_type = (typeof(g_windows.create_type))(void *)GetProcAddress(platform, "MFCreateMediaType");
        g_windows.wrap_stream =
            (typeof(g_windows.wrap_stream))(void *)GetProcAddress(platform, "MFCreateMFByteStreamOnStream");
        g_windows.create_reader =
            (typeof(g_windows.create_reader))(void *)GetProcAddress(reader, "MFCreateSourceReaderFromByteStream");
        g_windows.is_ready = g_windows.start != nullptr && g_windows.stop != nullptr &&
                             g_windows.create_type != nullptr && g_windows.wrap_stream != nullptr &&
                             g_windows.create_reader != nullptr;
    }
    return TRUE;
}

static bool is_ready(void) {
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    InitOnceExecuteOnce(&once, load, nullptr, nullptr);
    return g_windows.is_ready;
}

// ---- Opening

static constexpr DWORD FIRST = (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM;

static bool ask_for(IMFSourceReader *reader, const GUID *format) {
    IMFMediaType *type = nullptr;
    bool          ok   = SUCCEEDED(g_windows.create_type(&type)) &&
                         SUCCEEDED(IMFMediaType_SetGUID(type, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio)) &&
                         SUCCEEDED(IMFMediaType_SetGUID(type, &MF_MT_SUBTYPE, format)) &&
                         SUCCEEDED(IMFSourceReader_SetCurrentMediaType(reader, FIRST, nullptr, type));
    if (type != nullptr) {
        IMFMediaType_Release(type);
    }
    return ok;
}

// What the reader gives, in the words of SDL
static bool describe(IMFSourceReader *reader, SDL_AudioSpec *spec) {
    IMFMediaType *type = nullptr;
    GUID          format;
    UINT32        channels = 0, rate = 0, bits = 0;
    bool          ok = SUCCEEDED(IMFSourceReader_GetCurrentMediaType(reader, FIRST, &type)) &&
                       SUCCEEDED(IMFMediaType_GetGUID(type, &MF_MT_SUBTYPE, &format)) &&
                       SUCCEEDED(IMFMediaType_GetUINT32(type, &MF_MT_AUDIO_NUM_CHANNELS, &channels)) &&
                       SUCCEEDED(IMFMediaType_GetUINT32(type, &MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate)) &&
                       SUCCEEDED(IMFMediaType_GetUINT32(type, &MF_MT_AUDIO_BITS_PER_SAMPLE, &bits));
    if (type != nullptr) {
        IMFMediaType_Release(type);
    }
    SDL_AudioFormat found = SDL_AUDIO_UNKNOWN;
    if (ok && IsEqualGUID(&format, &MFAudioFormat_Float) && bits == 32) {
        found = SDL_AUDIO_F32LE;
    } else if (ok && IsEqualGUID(&format, &MFAudioFormat_PCM)) {
        found = bits == 8 ? SDL_AUDIO_U8 : bits == 16 ? SDL_AUDIO_S16LE : bits == 32 ? SDL_AUDIO_S32LE : found;
    }
    *spec = (SDL_AudioSpec){ found, (int)channels, (int)rate };
    return found != SDL_AUDIO_UNKNOWN && channels >= 1 && channels <= SOURCE_CHANNELS_MAX && rate >= SOURCE_RATE_MIN &&
           rate <= SOURCE_RATE_MAX;
}

static double read_seconds(IMFSourceReader *reader) {
    PROPVARIANT value;
    PropVariantInit(&value);
    double seconds = 0;
    if (SUCCEEDED(IMFSourceReader_GetPresentationAttribute(reader, (DWORD)MF_SOURCE_READER_MEDIASOURCE, &MF_PD_DURATION,
                                                           &value)) &&
        value.vt == VT_UI8) {
        seconds = (double)value.uhVal.QuadPart / 1e7;
    }
    PropVariantClear(&value);
    return seconds;
}

static bool open_reader(Decoder *decoder, const void *file, size_t size, Error *error) {
    IStream       *memory = size <= UINT32_MAX ? SHCreateMemStream(file, (UINT)size) : nullptr;
    IMFByteStream *bytes  = nullptr;
    SDL_AudioSpec  spec, wanted = { SDL_AUDIO_F32LE, 2, RATE };
    HRESULT        result = memory != nullptr ? g_windows.wrap_stream(memory, &bytes) : E_OUTOFMEMORY;
    if (SUCCEEDED(result)) {
        result = g_windows.create_reader(bytes, nullptr, &decoder->reader);
    }
    if (bytes != nullptr) {
        IMFByteStream_Release(bytes);
    }
    if (memory != nullptr) {
        IStream_Release(memory);
    }
    if (FAILED(result)) {
        return error_set(error, result == E_OUTOFMEMORY ? "no_memory" : "invalid", "decode",
                         result == E_OUTOFMEMORY ? "no memory for this sound"
                                                 : "this is no sound that Windows can read (0x%08lx)",
                         (unsigned long)result);
    }
    IMFSourceReader_SetStreamSelection(decoder->reader, (DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    IMFSourceReader_SetStreamSelection(decoder->reader, FIRST, TRUE);
    if (!(ask_for(decoder->reader, &MFAudioFormat_Float) && describe(decoder->reader, &spec)) &&
        !(ask_for(decoder->reader, &MFAudioFormat_PCM) && describe(decoder->reader, &spec))) {
        return error_set(error, "invalid", "decode", "Windows cannot decode this sound");
    }
    decoder->seconds   = read_seconds(decoder->reader);
    decoder->converter = SDL_CreateAudioStream(&spec, &wanted);
    return decoder->converter != nullptr || error_set(error, "no_memory", "decode", "no memory for this sound");
}

Decoder *decoder_open(const void *file, size_t size, Error *error) {
    Decoder *decoder = is_ready() ? calloc(1, sizeof(*decoder)) : nullptr;
    if (decoder == nullptr) {
        error_set(error, g_windows.is_ready ? "no_memory" : "unsupported", "decode",
                  g_windows.is_ready
                      ? "no memory for this sound"
                      : "this Windows has no codecs. Its N editions get them with the Media Feature Pack");
        return nullptr;
    }
    decoder->has_com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    HRESULT result   = g_windows.start(MF_VERSION, MFSTARTUP_LITE);
    if (FAILED(result)) {
        error_set(error, "failed", "decode", "the codecs of Windows do not start (0x%08lx)", (unsigned long)result);
        if (decoder->has_com) {
            CoUninitialize();
        }
        free(decoder);
        return nullptr;
    }
    if (!open_reader(decoder, file, size, error)) {
        decoder_close(decoder);
        return nullptr;
    }
    return decoder;
}

void decoder_close(Decoder *decoder) {
    if (decoder == nullptr) {
        return;
    }
    if (decoder->reader != nullptr) {
        IMFSourceReader_Release(decoder->reader);
    }
    SDL_DestroyAudioStream(decoder->converter);
    g_windows.stop();
    if (decoder->has_com) {
        CoUninitialize();
    }
    free(decoder);
}

double decoder_seconds(const Decoder *decoder) {
    return decoder->seconds;
}

// ---- Reading

static bool put(Decoder *decoder, IMFSample *sample) {
    IMFMediaBuffer *buffer = nullptr;
    BYTE           *data;
    DWORD           size;
    bool            ok = SUCCEEDED(IMFSample_ConvertToContiguousBuffer(sample, &buffer));
    if (ok) {
        ok = SUCCEEDED(IMFMediaBuffer_Lock(buffer, &data, nullptr, &size));
        if (ok) {
            ok = size <= INT32_MAX && SDL_PutAudioStreamData(decoder->converter, data, (int)size);
            IMFMediaBuffer_Unlock(buffer);
        }
        IMFMediaBuffer_Release(buffer);
    }
    return ok;
}

static void decode_more(Decoder *decoder) {
    IMFSample *sample = nullptr;
    DWORD      flags  = 0;
    HRESULT    result = IMFSourceReader_ReadSample(decoder->reader, FIRST, 0, nullptr, &flags, nullptr, &sample);
    bool       ok     = SUCCEEDED(result) && (sample == nullptr || put(decoder, sample));
    if (sample != nullptr) {
        IMFSample_Release(sample);
    }
    // One that changes its format in the middle is damaged, or made to cause trouble
    if (!ok || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM |
                         MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)) != 0) {
        decoder->is_over = true;
        SDL_FlushAudioStream(decoder->converter);
    }
}

size_t decoder_read(Decoder *decoder, float *out, size_t frames) {
    constexpr size_t FRAME = 2 * sizeof(float);
    size_t           done  = 0;
    while (done < frames) {
        size_t piece = frames - done < RATE ? frames - done : RATE;
        int    size  = SDL_GetAudioStreamData(decoder->converter, out + 2 * done, (int)(piece * FRAME));
        done += size > 0 ? (size_t)size / FRAME : 0;
        if (size <= 0 && decoder->is_over) {
            break;
        }
        if (size <= 0) {
            decode_more(decoder);
        }
    }
    return done;
}
