// C++ only because the Direct2D headers are awkward in C: no exceptions, RTTI or standard library.
#include "render/render.h"

#include <d2d1_3.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dxgi1_2.h>
#include <stdlib.h>

namespace {

// Releases a COM object when it goes out of scope or is assigned again
template <class T> struct Com {
    T *ptr                      = nullptr;
    Com()                       = default;
    Com(const Com &)            = delete;
    Com &operator=(const Com &) = delete;
    ~Com() { reset(); }
    void reset() {
        if (ptr != nullptr)
            ptr->Release();
        ptr = nullptr;
    }
    T **out() {
        reset();
        return &ptr;
    }
    T *operator->() const { return ptr; }
};

// The objects start as zeroed memory, which is a valid empty Com
template <class T> T *create() {
    return static_cast<T *>(calloc(1, sizeof(T)));
}
template <class T> void destroy(T *object) {
    if (object != nullptr) {
        object->~T();
        free(object);
    }
}

D2D1_COLOR_F color_from(uint32_t argb) {
    return { ((argb >> 16) & 255) / 255.0f, ((argb >> 8) & 255) / 255.0f, (argb & 255) / 255.0f,
             (argb >> 24) / 255.0f };
}

} // namespace

// Members are released in reverse order
struct Renderer {
    Com<ID3D11Device>         d3d;
    Com<IDXGIDevice1>         dxgi;
    Com<IDXGIFactory2>        factory;
    Com<ID2D1Factory1>        d2d;
    Com<ID2D1Device>          device;
    Com<ID2D1DeviceContext>   context;
    Com<ID2D1SolidColorBrush> brush;
    Com<IDCompositionDevice>  composition;
    Com<IDWriteFactory>       write;
    Com<IDWriteTextFormat>    formats[FONT_COUNT];
    Com<IDWriteInlineObject>  ellipsis;
};

struct Layout {
    Com<IDWriteTextLayout> text;
    float                  width, height;
};

struct Surface {
    Renderer                *renderer; // Not owned
    Com<IDXGISwapChain1>     swap_chain;
    Com<ID2D1Bitmap1>        target;
    Com<IDCompositionTarget> root;
    Com<IDCompositionVisual> visual;
};

static bool has_font(const Renderer *renderer, const wchar_t *family) {
    Com<IDWriteFontCollection> fonts;
    UINT32                     index = 0;
    BOOL                       found = FALSE;
    return SUCCEEDED(renderer->write->GetSystemFontCollection(fonts.out())) &&
           SUCCEEDED(fonts->FindFamilyName(family, &index, &found)) && found;
}

static bool create_fonts(Renderer *r, const RendererOptions *options) {
    const struct {
        float              size;
        DWRITE_FONT_WEIGHT weight;
    } FONTS[FONT_COUNT] = {
        { 1, DWRITE_FONT_WEIGHT_NORMAL },
        { 1, DWRITE_FONT_WEIGHT_SEMI_BOLD },
        { 1.6f, DWRITE_FONT_WEIGHT_SEMI_BOLD },
        { 0.9f, DWRITE_FONT_WEIGHT_NORMAL },
    };
    const wchar_t *icons = has_font(r, options->icon_family) ? options->icon_family : L"Segoe MDL2 Assets";
    for (int i = 0; i < FONT_COUNT; i++) {
        if (FAILED(r->write->CreateTextFormat(i == FONT_ICON ? icons : options->family, nullptr, FONTS[i].weight,
                                              DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                              options->size * FONTS[i].size, L"", r->formats[i].out())))
            return false;
    }
    return SUCCEEDED(r->write->CreateEllipsisTrimmingSign(r->formats[FONT_BODY].ptr, r->ellipsis.out()));
}

static bool init(Renderer *r, const RendererOptions *options) {
    // WARP draws on the CPU, which avoids loading the GPU driver
    D3D_DRIVER_TYPE   driver = options->gpu ? D3D_DRIVER_TYPE_HARDWARE : D3D_DRIVER_TYPE_WARP;
    UINT              flags  = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_SINGLETHREADED;
    Com<IDXGIAdapter> adapter;
    return SUCCEEDED(D3D11CreateDevice(nullptr, driver, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, r->d3d.out(),
                                       nullptr, nullptr)) &&
           SUCCEEDED(r->d3d->QueryInterface(IID_PPV_ARGS(r->dxgi.out()))) &&
           SUCCEEDED(r->dxgi->GetAdapter(adapter.out())) &&
           SUCCEEDED(adapter->GetParent(IID_PPV_ARGS(r->factory.out()))) &&
           SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, r->d2d.out())) &&
           SUCCEEDED(r->d2d->CreateDevice(r->dxgi.ptr, r->device.out())) &&
           SUCCEEDED(r->device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, r->context.out())) &&
           SUCCEEDED(r->context->CreateSolidColorBrush(color_from(0xFFFFFFFF), r->brush.out())) &&
           SUCCEEDED(DCompositionCreateDevice(r->dxgi.ptr, IID_PPV_ARGS(r->composition.out()))) &&
           SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                         reinterpret_cast<IUnknown **>(r->write.out()))) &&
           create_fonts(r, options);
}

Renderer *renderer_create(const RendererOptions *options) {
    Renderer *renderer = create<Renderer>();
    if (renderer != nullptr && !init(renderer, options)) {
        destroy(renderer);
        return nullptr;
    }
    return renderer;
}

void renderer_destroy(Renderer *renderer) {
    destroy(renderer);
}

// ---- Text

static bool init(Layout *layout, Renderer *r, Font font, const wchar_t *text, size_t length, float width,
                 LayoutKind kind) {
    constexpr float     ANY      = 1e6f;
    DWRITE_TEXT_METRICS metrics  = {};
    DWRITE_TRIMMING     trimming = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
    width                        = width > 1 ? width : 1;
    if (FAILED(r->write->CreateTextLayout(text, static_cast<UINT32>(length), r->formats[font].ptr,
                                          kind == LAYOUT_WRAPPED ? width : ANY, ANY, layout->text.out())) ||
        FAILED(layout->text->SetWordWrapping(kind == LAYOUT_WRAPPED ? DWRITE_WORD_WRAPPING_WRAP
                                                                    : DWRITE_WORD_WRAPPING_NO_WRAP)) ||
        FAILED(layout->text->GetMetrics(&metrics)))
        return false;
    layout->width  = metrics.widthIncludingTrailingWhitespace;
    layout->height = metrics.height;
    if (kind != LAYOUT_SHORTENED || layout->width <= width)
        return true;
    layout->width = width;
    return SUCCEEDED(layout->text->SetMaxWidth(width)) &&
           SUCCEEDED(layout->text->SetTrimming(&trimming, r->ellipsis.ptr));
}

Layout *layout_create(Renderer *renderer, Font font, const wchar_t *text, size_t length, float width, LayoutKind kind) {
    Layout *layout = renderer != nullptr ? create<Layout>() : nullptr;
    if (layout != nullptr && !init(layout, renderer, font, text, length, width, kind)) {
        destroy(layout);
        return nullptr;
    }
    return layout;
}

void layout_destroy(Layout *layout) {
    destroy(layout);
}

float layout_width(const Layout *layout) {
    return layout != nullptr ? layout->width : 0;
}

float layout_height(const Layout *layout) {
    return layout != nullptr ? layout->height : 0;
}

Box layout_caret(const Layout *layout, size_t index) {
    FLOAT                   x = 0, y = 0;
    DWRITE_HIT_TEST_METRICS metrics = {};
    if (layout == nullptr ||
        FAILED(layout->text->HitTestTextPosition(static_cast<UINT32>(index), FALSE, &x, &y, &metrics)))
        return {};
    return { x, metrics.top, 0, metrics.height };
}

// The positions between which the caret is in the line at `y`
static void find_line(const Layout *layout, float y, UINT32 *first, UINT32 *last) {
    UINT32 count = 0;
    layout->text->GetLineMetrics(nullptr, 0, &count);
    auto *lines = static_cast<DWRITE_LINE_METRICS *>(calloc(count > 0 ? count : 1, sizeof(DWRITE_LINE_METRICS)));
    *first      = 0;
    *last       = UINT32_MAX;
    if (lines != nullptr && SUCCEEDED(layout->text->GetLineMetrics(lines, count, &count))) {
        UINT32 i = 0;
        for (float top = 0; i + 1 < count && y >= top + lines[i].height; i++) {
            top += lines[i].height;
            *first += lines[i].length;
        }
        // Where Windows has broken a line, its end is the start of the next one
        UINT32 beyond = lines[i].newlineLength > 0 ? lines[i].newlineLength : i + 1 < count ? 1 : 0;
        *last         = *first + lines[i].length - (beyond < lines[i].length ? beyond : lines[i].length);
    }
    free(lines);
}

size_t layout_nearest(const Layout *layout, float x, float y) {
    BOOL                    trailing = FALSE, inside = FALSE;
    DWRITE_HIT_TEST_METRICS metrics = {};
    if (layout == nullptr || FAILED(layout->text->HitTestPoint(x, y, &trailing, &inside, &metrics)))
        return 0;
    UINT32 first, last, at = metrics.textPosition + (trailing ? metrics.length : 0);
    find_line(layout, y, &first, &last);
    return at < first ? first : at > last ? last : at;
}

size_t layout_selection(const Layout *layout, size_t from, size_t to, Box *boxes, size_t max) {
    constexpr UINT32        MOST = 128;
    DWRITE_HIT_TEST_METRICS found[MOST];
    UINT32                  count = 0;
    if (layout == nullptr || from >= to ||
        FAILED(layout->text->HitTestTextRange(static_cast<UINT32>(from), static_cast<UINT32>(to - from), 0, 0, found,
                                              max < MOST ? static_cast<UINT32>(max) : MOST, &count)))
        return 0;
    for (UINT32 i = 0; i < count; i++)
        boxes[i] = { found[i].left, found[i].top, found[i].width, found[i].height };
    return count;
}

// ---- Surfaces

static bool create_target(Surface *s, float dpi) {
    D2D1_BITMAP_PROPERTIES1 bitmap = {};
    bitmap.pixelFormat             = { DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED };
    bitmap.dpiX                    = dpi;
    bitmap.dpiY                    = dpi;
    bitmap.bitmapOptions           = D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW;
    Com<IDXGISurface> buffer;
    return SUCCEEDED(s->swap_chain->GetBuffer(0, IID_PPV_ARGS(buffer.out()))) &&
           SUCCEEDED(s->renderer->context->CreateBitmapFromDxgiSurface(buffer.ptr, &bitmap, s->target.out()));
}

static bool init(Surface *s, HWND window, uint32_t width_px, uint32_t height_px, float dpi, bool over_children) {
    Renderer             *r    = s->renderer;
    DXGI_SWAP_CHAIN_DESC1 desc = {};
    desc.Width                 = width_px;
    desc.Height                = height_px;
    desc.Format                = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count      = 1;
    desc.BufferUsage           = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount           = 2;
    desc.SwapEffect            = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.AlphaMode             = DXGI_ALPHA_MODE_PREMULTIPLIED;
    return SUCCEEDED(r->factory->CreateSwapChainForComposition(r->d3d.ptr, &desc, nullptr, s->swap_chain.out())) &&
           create_target(s, dpi) &&
           SUCCEEDED(r->composition->CreateTargetForHwnd(window, over_children, s->root.out())) &&
           SUCCEEDED(r->composition->CreateVisual(s->visual.out())) &&
           SUCCEEDED(s->visual->SetContent(s->swap_chain.ptr)) && SUCCEEDED(s->root->SetRoot(s->visual.ptr)) &&
           SUCCEEDED(r->composition->Commit());
}

Surface *surface_create(Renderer *renderer, HWND window, uint32_t width_px, uint32_t height_px, float dpi,
                        bool over_children) {
    Surface *surface = create<Surface>();
    if (surface == nullptr) {
        return nullptr;
    }
    surface->renderer = renderer;
    if (!init(surface, window, width_px, height_px, dpi, over_children)) {
        destroy(surface);
        return nullptr;
    }
    return surface;
}

void surface_destroy(Surface *surface) {
    destroy(surface);
}

bool surface_resize(Surface *surface, uint32_t width_px, uint32_t height_px, float dpi) {
    surface->renderer->context->SetTarget(nullptr);
    surface->target.reset(); // Nobody may hold on to the old buffers
    return SUCCEEDED(surface->swap_chain->ResizeBuffers(0, width_px, height_px, DXGI_FORMAT_UNKNOWN, 0)) &&
           create_target(surface, dpi);
}

void surface_begin(Surface *surface, uint32_t background) {
    ID2D1DeviceContext *context = surface->renderer->context.ptr;
    float               dpi_x = 96, dpi_y = 96;
    surface->target->GetDpi(&dpi_x, &dpi_y);
    context->SetTarget(surface->target.ptr);
    context->SetDpi(dpi_x, dpi_y);
    // ClearType needs a surface without transparency
    context->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    context->BeginDraw();
    context->Clear(color_from(background));
}

// Beyond half the size, Direct2D would stretch the corners
static D2D1_ROUNDED_RECT rounded(Box box, float radius) {
    float most = (box.width < box.height ? box.width : box.height) / 2;
    radius     = radius < most ? radius : most;
    return { { box.x, box.y, box.x + box.width, box.y + box.height }, radius, radius };
}

void surface_fill(Surface *surface, Box box, float radius, uint32_t color) {
    Renderer *r = surface->renderer;
    r->brush->SetColor(color_from(color));
    r->context->FillRoundedRectangle(rounded(box, radius), r->brush.ptr);
}

void surface_outline(Surface *surface, Box box, float radius, float thickness, uint32_t color) {
    Renderer *r      = surface->renderer;
    float     half   = thickness / 2; // Direct2D draws on both sides of the line
    Box       middle = { box.x + half, box.y + half, box.width - thickness, box.height - thickness };
    r->brush->SetColor(color_from(color));
    r->context->DrawRoundedRectangle(rounded(middle, radius > half ? radius - half : 0), r->brush.ptr, thickness);
}

void surface_layout(Surface *surface, const Layout *layout, float x, float y, uint32_t color) {
    if (layout != nullptr) {
        surface->renderer->brush->SetColor(color_from(color));
        surface->renderer->context->DrawTextLayout({ x, y }, layout->text.ptr, surface->renderer->brush.ptr,
                                                   D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    }
}

void surface_clip(Surface *surface, Box box) {
    surface->renderer->context->PushAxisAlignedClip({ box.x, box.y, box.x + box.width, box.y + box.height },
                                                    D2D1_ANTIALIAS_MODE_ALIASED);
}

void surface_unclip(Surface *surface) {
    surface->renderer->context->PopAxisAlignedClip();
}

bool surface_end(Surface *surface) {
    // Without waiting for the screen: redraws that follow each other quickly would hold up the program
    HRESULT drawn = surface->renderer->context->EndDraw();
    surface->renderer->context->SetTarget(nullptr);
    return SUCCEEDED(drawn) && SUCCEEDED(surface->swap_chain->Present(0, 0));
}
