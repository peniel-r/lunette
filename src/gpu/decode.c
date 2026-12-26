#define COBJMACROS
#include "gpu/decode.h"
#include "kernel/app.h"

#include <windows.h>

#include <wincodec.h>

static bool fail(Error *error, HRESULT result) {
    bool is_memory = result == E_OUTOFMEMORY || result == WINCODEC_ERR_IMAGESIZEOUTOFRANGE;
    error_set(error, is_memory ? "no_memory" : "invalid", "decode",
              is_memory ? "no memory for this picture" : "this is no complete picture (0x%08lx)",
              (unsigned long)result);
    return false;
}

// By their first bytes. All other formats that Windows may have a codec for stay out
static const CLSID *decoder_for(const uint8_t *file, size_t size) {
    static const uint8_t PNG[] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' }, JPEG[] = { 0xFF, 0xD8, 0xFF };
    if (size >= sizeof(PNG) && memcmp(file, PNG, sizeof(PNG)) == 0) {
        return &CLSID_WICPngDecoder;
    }
    return size >= sizeof(JPEG) && memcmp(file, JPEG, sizeof(JPEG)) == 0 ? &CLSID_WICJpegDecoder : nullptr;
}

static bool read_frame(App *app, IWICImagingFactory *factory, IWICBitmapFrameDecode *frame, Pixels *pixels,
                       Error *error) {
    IWICFormatConverter *converter = nullptr;
    HRESULT              result    = IWICBitmapFrameDecode_GetSize(frame, &pixels->width, &pixels->height);
    if (SUCCEEDED(result) &&
        (pixels->width == 0 || pixels->height == 0 || pixels->width > PICTURE_MAX || pixels->height > PICTURE_MAX)) {
        error_set(error, "too_large", "decode", "a picture has at most %u x %u pixels, not %u x %u", PICTURE_MAX,
                  PICTURE_MAX, pixels->width, pixels->height);
        return false;
    }
    size_t row = (size_t)pixels->width * 4, size = row * pixels->height;
    if (SUCCEEDED(result)) {
        result = IWICImagingFactory_CreateFormatConverter(factory, &converter);
    }
    if (SUCCEEDED(result)) {
        result = IWICFormatConverter_Initialize(converter, (IWICBitmapSource *)frame, &GUID_WICPixelFormat32bppPRGBA,
                                                WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
    }
    if (SUCCEEDED(result)) {
        pixels->data = app_allocate(app, size);
        result       = pixels->data != nullptr ? S_OK : E_OUTOFMEMORY;
    }
    // Some rows at a time: the function has 32 bits for the size
    for (uint32_t y = 0; SUCCEEDED(result) && y < pixels->height; y += 1024) {
        INT     height = (INT)(pixels->height - y < 1024 ? pixels->height - y : 1024);
        WICRect part   = { 0, (INT)y, (INT)pixels->width, height };
        result         = IWICFormatConverter_CopyPixels(converter, &part, (UINT)row, (UINT)(row * (size_t)height),
                                                        pixels->data + row * y);
    }
    if (converter != nullptr) {
        IWICFormatConverter_Release(converter);
    }
    return SUCCEEDED(result) || fail(error, result);
}

static bool decode(App *app, const void *file, size_t size, const CLSID *id, Pixels *pixels, Error *error) {
    IWICImagingFactory    *factory = nullptr;
    IWICStream            *stream  = nullptr;
    IWICBitmapDecoder     *decoder = nullptr;
    IWICBitmapFrameDecode *frame   = nullptr;
    HRESULT result = CoCreateInstance(&CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory,
                                      (void **)&factory);
    if (SUCCEEDED(result)) {
        result = IWICImagingFactory_CreateStream(factory, &stream);
    }
    if (SUCCEEDED(result)) { // It only reads, although the parameter is not const
        result = IWICStream_InitializeFromMemory(stream, (BYTE *)file, (DWORD)size);
    }
    if (SUCCEEDED(result)) {
        result = CoCreateInstance(id, nullptr, CLSCTX_INPROC_SERVER, &IID_IWICBitmapDecoder, (void **)&decoder);
    }
    if (SUCCEEDED(result)) {
        result = IWICBitmapDecoder_Initialize(decoder, (IStream *)stream, WICDecodeMetadataCacheOnDemand);
    }
    if (SUCCEEDED(result)) {
        result = IWICBitmapDecoder_GetFrame(decoder, 0, &frame);
    }
    bool ok = SUCCEEDED(result) ? read_frame(app, factory, frame, pixels, error) : fail(error, result);
    if (frame != nullptr) {
        IWICBitmapFrameDecode_Release(frame);
    }
    if (decoder != nullptr) {
        IWICBitmapDecoder_Release(decoder);
    }
    if (stream != nullptr) {
        IWICStream_Release(stream);
    }
    if (factory != nullptr) {
        IWICImagingFactory_Release(factory);
    }
    return ok;
}

bool pixels_decode(App *app, const void *file, size_t size, Pixels *pixels, Error *error) {
    const CLSID *id = size <= UINT32_MAX ? decoder_for(file, size) : nullptr;
    *pixels         = (Pixels){};
    if (id == nullptr) {
        error_set(error, "invalid", "decode", "this is no PNG or JPEG file");
        return false;
    }
    HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool    ok  = decode(app, file, size, id, pixels, error);
    if (!ok) {
        pixels_free(app, pixels);
    }
    if (SUCCEEDED(com)) {
        CoUninitialize();
    }
    return ok;
}

void pixels_free(App *app, Pixels *pixels) {
    app_free(app, pixels->data, (size_t)pixels->width * pixels->height * 4);
    *pixels = (Pixels){};
}
