#include "gpu/gpu.h"
#include "kernel/app.h"

#include <SDL3/SDL.h>
#include <stdlib.h>

static const uint8_t VERTEX_SHADER[] = {
#embed "shaders/canvas_vertex.dxil"
};
static const uint8_t PIXEL_SHADER[] = {
#embed "shaders/canvas_pixel.dxil"
};

constexpr int                  FORMATS_MAX = 4;
constexpr SDL_GPUTextureFormat READ_FORMAT = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

struct Gpu {
    SDL_GPUDevice  *device;
    SDL_GPUShader  *vertex_shader, *pixel_shader;
    SDL_GPUSampler *smooth;
    SDL_GPUTexture *white; // The picture of shapes, one pixel
    bool            has_video, is_white;
    struct {
        SDL_GPUTextureFormat     format;
        SDL_GPUGraphicsPipeline *pipeline;
    } pipelines[FORMATS_MAX];
    SDL_GPUBuffer         *vertices, *indices;
    SDL_GPUTransferBuffer *transfer;
    uint32_t               vertices_size, indices_size, transfer_size;
};

struct GpuWindow {
    App        *app;
    Gpu        *gpu;
    SDL_Window *window;
    bool        is_claimed;
};

// ---- The device

static SDL_GPUShader *create_shader(SDL_GPUDevice *device, SDL_GPUShaderStage stage, const uint8_t *code, size_t size,
                                    const char *entry) {
    bool is_vertex = stage == SDL_GPU_SHADERSTAGE_VERTEX;
    return SDL_CreateGPUShader(device, &(SDL_GPUShaderCreateInfo){ .code                = code,
                                                                   .code_size           = size,
                                                                   .entrypoint          = entry,
                                                                   .format              = SDL_GPU_SHADERFORMAT_DXIL,
                                                                   .stage               = stage,
                                                                   .num_samplers        = is_vertex ? 0 : 1,
                                                                   .num_uniform_buffers = is_vertex ? 1 : 0 });
}

static SDL_GPUTexture *create_texture(Gpu *gpu, SDL_GPUTextureUsageFlags usage, SDL_GPUTextureFormat format,
                                      uint32_t width, uint32_t height) {
    return SDL_CreateGPUTexture(gpu->device, &(SDL_GPUTextureCreateInfo){ .type   = SDL_GPU_TEXTURETYPE_2D,
                                                                          .format = format,
                                                                          .usage  = usage,
                                                                          .width  = width,
                                                                          .height = height,
                                                                          .layer_count_or_depth = 1,
                                                                          .num_levels           = 1 });
}

static bool set_up(Gpu *gpu) {
    // SDL keeps the screen on otherwise, which only the app should decide
    SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");
    SDL_SetHint(SDL_HINT_TIMER_RESOLUTION, "0"); // Nor should it wake the PC a thousand times each second
    gpu->has_video = SDL_InitSubSystem(SDL_INIT_VIDEO);
    gpu->device    = gpu->has_video ? SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXIL, false, "direct3d12") : nullptr;
    if (gpu->device == nullptr) {
        return false;
    }
    gpu->vertex_shader =
        create_shader(gpu->device, SDL_GPU_SHADERSTAGE_VERTEX, VERTEX_SHADER, sizeof(VERTEX_SHADER), "vertex_main");
    gpu->pixel_shader =
        create_shader(gpu->device, SDL_GPU_SHADERSTAGE_FRAGMENT, PIXEL_SHADER, sizeof(PIXEL_SHADER), "pixel_main");
    gpu->smooth = SDL_CreateGPUSampler(
        gpu->device, &(SDL_GPUSamplerCreateInfo){ .min_filter     = SDL_GPU_FILTER_LINEAR,
                                                  .mag_filter     = SDL_GPU_FILTER_LINEAR,
                                                  .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
                                                  .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE });
    // It is filled by the first frame, by clearing it
    gpu->white =
        create_texture(gpu, SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, READ_FORMAT, 1, 1);
    return gpu->vertex_shader != nullptr && gpu->pixel_shader != nullptr && gpu->smooth != nullptr &&
           gpu->white != nullptr;
}

Gpu *gpu_create(Error *error) {
    Gpu *gpu = calloc(1, sizeof(*gpu));
    if (gpu == nullptr) {
        error_set(error, "no_memory", "start the GPU", "no memory");
        return nullptr;
    }
    if (!set_up(gpu)) {
        error_set(error, "not_supported", "start the GPU", "Direct3D 12 does not work here: %s", SDL_GetError());
        gpu_destroy(gpu);
        return nullptr;
    }
    return gpu;
}

void gpu_destroy(Gpu *gpu) {
    if (gpu == nullptr) {
        return;
    }
    if (gpu->device != nullptr) {
        SDL_WaitForGPUIdle(gpu->device);
        for (int i = 0; i < FORMATS_MAX; i++) {
            SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->pipelines[i].pipeline);
        }
        SDL_ReleaseGPUBuffer(gpu->device, gpu->vertices);
        SDL_ReleaseGPUBuffer(gpu->device, gpu->indices);
        SDL_ReleaseGPUTransferBuffer(gpu->device, gpu->transfer);
        SDL_ReleaseGPUTexture(gpu->device, gpu->white);
        SDL_ReleaseGPUSampler(gpu->device, gpu->smooth);
        SDL_ReleaseGPUShader(gpu->device, gpu->vertex_shader);
        SDL_ReleaseGPUShader(gpu->device, gpu->pixel_shader);
        SDL_DestroyGPUDevice(gpu->device);
    }
    if (gpu->has_video) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }
    free(gpu);
}

static SDL_GPUGraphicsPipeline *create_pipeline(const Gpu *gpu, SDL_GPUTextureFormat format) {
    static const SDL_GPUVertexAttribute ATTRIBUTES[] = {
        { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(Vertex, position) },
        { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(Vertex, place) },
        { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(Vertex, half) },
        { 3, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(Vertex, radius) },
        { 4, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(Vertex, part) },
        { 5, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(Vertex, color) },
    };
    const SDL_GPUColorTargetDescription TARGET = {
        .format      = format,
        .blend_state = { .src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
                         .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                         .color_blend_op        = SDL_GPU_BLENDOP_ADD,
                         .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
                         .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                         .alpha_blend_op        = SDL_GPU_BLENDOP_ADD,
                         .enable_blend          = true },
    };
    return SDL_CreateGPUGraphicsPipeline(
        gpu->device, &(SDL_GPUGraphicsPipelineCreateInfo){
                         .vertex_shader      = gpu->vertex_shader,
                         .fragment_shader    = gpu->pixel_shader,
                         .vertex_input_state = { .vertex_buffer_descriptions =
                                                     &(SDL_GPUVertexBufferDescription){ .pitch = sizeof(Vertex) },
                                                 .num_vertex_buffers    = 1,
                                                 .vertex_attributes     = ATTRIBUTES,
                                                 .num_vertex_attributes = sizeof(ATTRIBUTES) / sizeof(ATTRIBUTES[0]) },
                         .primitive_type     = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
                         .target_info        = { .color_target_descriptions = &TARGET, .num_color_targets = 1 },
                     });
}

// Windows on other monitors may have another format
static SDL_GPUGraphicsPipeline *pipeline_for(Gpu *gpu, SDL_GPUTextureFormat format) {
    for (int i = 0; i < FORMATS_MAX; i++) {
        if (gpu->pipelines[i].pipeline == nullptr) {
            gpu->pipelines[i].format   = format;
            gpu->pipelines[i].pipeline = create_pipeline(gpu, format);
        }
        if (gpu->pipelines[i].format == format) {
            return gpu->pipelines[i].pipeline;
        }
    }
    return nullptr;
}

// ---- One frame

static bool make_buffer(const Gpu *gpu, SDL_GPUBuffer **buffer, uint32_t *size, uint32_t needed,
                        SDL_GPUBufferUsageFlags usage) {
    if (needed > *size) {
        SDL_ReleaseGPUBuffer(gpu->device, *buffer);
        *size   = needed > UINT32_MAX / 2 ? needed : needed * 2;
        *buffer = SDL_CreateGPUBuffer(gpu->device, &(SDL_GPUBufferCreateInfo){ .usage = usage, .size = *size });
        *size   = *buffer != nullptr ? *size : 0;
    }
    return *buffer != nullptr;
}

static void upload(SDL_GPUCopyPass *pass, SDL_GPUTransferBuffer *from, uint32_t offset, SDL_GPUBuffer *to,
                   uint32_t size) {
    SDL_UploadToGPUBuffer(pass, &(SDL_GPUTransferBufferLocation){ from, offset }, &(SDL_GPUBufferRegion){ to, 0, size },
                          true);
}

// `cycle` is true everywhere: SDL then takes other memory if the GPU still reads what is there
static bool upload_frame(Gpu *gpu, SDL_GPUCommandBuffer *commands, const Frame *frame) {
    uint32_t vertices = (uint32_t)(frame->vertex_count * sizeof(Vertex));
    uint32_t indices  = (uint32_t)(frame->index_count * sizeof(uint32_t));
    uint32_t needed   = vertices + indices;
    if (needed > gpu->transfer_size) {
        SDL_ReleaseGPUTransferBuffer(gpu->device, gpu->transfer);
        gpu->transfer = SDL_CreateGPUTransferBuffer(
            gpu->device,
            &(SDL_GPUTransferBufferCreateInfo){ .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = needed * 2 });
        gpu->transfer_size = gpu->transfer != nullptr ? needed * 2 : 0;
    }
    uint8_t *mapped =
        gpu->transfer != nullptr &&
                make_buffer(gpu, &gpu->vertices, &gpu->vertices_size, vertices, SDL_GPU_BUFFERUSAGE_VERTEX) &&
                make_buffer(gpu, &gpu->indices, &gpu->indices_size, indices, SDL_GPU_BUFFERUSAGE_INDEX)
            ? SDL_MapGPUTransferBuffer(gpu->device, gpu->transfer, true)
            : nullptr;
    if (mapped == nullptr) {
        return false;
    }
    memcpy(mapped, frame->vertices, vertices);
    memcpy(mapped + vertices, frame->indices, indices);
    SDL_UnmapGPUTransferBuffer(gpu->device, gpu->transfer);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
    upload(pass, gpu->transfer, 0, gpu->vertices, vertices);
    upload(pass, gpu->transfer, vertices, gpu->indices, indices);
    SDL_EndGPUCopyPass(pass);
    return true;
}

static SDL_FColor clear_color(uint32_t color) {
    float alpha = (float)(color >> 24) / 255;
    return (SDL_FColor){ (float)(color >> 16 & 255) / 255 * alpha, (float)(color >> 8 & 255) / 255 * alpha,
                         (float)(color & 255) / 255 * alpha, alpha };
}

static SDL_GPURenderPass *begin_pass(SDL_GPUCommandBuffer *commands, SDL_GPUTexture *target, uint32_t color) {
    return SDL_BeginGPURenderPass(commands,
                                  &(SDL_GPUColorTargetInfo){ .texture     = target,
                                                             .clear_color = clear_color(color),
                                                             .load_op     = SDL_GPU_LOADOP_CLEAR,
                                                             .store_op    = SDL_GPU_STOREOP_STORE },
                                  1, nullptr);
}

static void draw_batches(const Gpu *gpu, SDL_GPURenderPass *pass, const Frame *frame, uint32_t width, uint32_t height) {
    SDL_BindGPUVertexBuffers(pass, 0, &(SDL_GPUBufferBinding){ .buffer = gpu->vertices }, 1);
    SDL_BindGPUIndexBuffer(pass, &(SDL_GPUBufferBinding){ .buffer = gpu->indices }, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    SDL_BindGPUFragmentSamplers(pass, 0, &(SDL_GPUTextureSamplerBinding){ gpu->white, gpu->smooth }, 1);
    for (size_t i = 0; i < frame->batch_count; i++) {
        const Batch *batch = &frame->batches[i];
        SDL_Rect     clip  = { batch->clip.left, batch->clip.top, SDL_min(batch->clip.right, (int)width),
                               SDL_min(batch->clip.bottom, (int)height) };
        clip.w -= clip.x;
        clip.h -= clip.y;
        if (clip.w > 0 && clip.h > 0) { // The window can be smaller by now
            SDL_SetGPUScissor(pass, &clip);
            SDL_DrawGPUIndexedPrimitives(pass, batch->count, 1, batch->first, 0, 0);
        }
    }
}

static bool draw_frame_to(Gpu *gpu, SDL_GPUCommandBuffer *commands, const Frame *frame, SDL_GPUTexture *target,
                          SDL_GPUTextureFormat format, uint32_t width, uint32_t height) {
    SDL_GPUGraphicsPipeline *pipeline = pipeline_for(gpu, format);
    if (pipeline == nullptr || (frame->batch_count > 0 && !upload_frame(gpu, commands, frame))) {
        return false;
    }
    if (!gpu->is_white) {
        SDL_EndGPURenderPass(begin_pass(commands, gpu->white, 0xFFFFFFFF));
        gpu->is_white = true;
    }
    float size[2] = { (float)width, (float)height };
    SDL_PushGPUVertexUniformData(commands, 0, size, sizeof(size));
    SDL_GPURenderPass *pass = begin_pass(commands, target, frame->background);
    if (pass == nullptr) {
        return false;
    }
    if (frame->batch_count > 0) {
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        draw_batches(gpu, pass, frame, width, height);
    }
    SDL_EndGPURenderPass(pass);
    return true;
}

// ---- Windows

GpuWindow *gpu_window_create(Gpu *gpu, App *app, HWND child, Error *error) {
    GpuWindow *window = app_allocate(app, sizeof(*window));
    if (window == nullptr) {
        error_set(error, "no_memory", "create a canvas", "no memory");
        return nullptr;
    }
    window->app                 = app;
    window->gpu                 = gpu;
    SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_SetPointerProperty(properties, SDL_PROP_WINDOW_CREATE_WIN32_HWND_POINTER, child);
    window->window = SDL_CreateWindowWithProperties(properties);
    SDL_DestroyProperties(properties);
    window->is_claimed = window->window != nullptr && SDL_ClaimWindowForGPUDevice(gpu->device, window->window);
    if (!window->is_claimed) {
        error_set(error, "failed", "create a canvas", "%s", SDL_GetError());
        gpu_window_destroy(window);
        return nullptr;
    }
    return window;
}

void gpu_window_destroy(GpuWindow *window) {
    if (window == nullptr) {
        return;
    }
    if (window->is_claimed) {
        SDL_ReleaseWindowFromGPUDevice(window->gpu->device, window->window);
    }
    SDL_DestroyWindow(window->window); // Not the window itself, which is not of SDL
    app_free(window->app, window, sizeof(*window));
}

Shown gpu_show(GpuWindow *window, const Draw *draw) {
    Gpu                  *gpu      = window->gpu;
    Frame                 frame    = draw_frame(draw);
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(gpu->device);
    SDL_GPUTexture       *target   = nullptr;
    uint32_t              width = 0, height = 0;
    if (commands == nullptr) {
        return SHOWN_LOST;
    }
    bool ok = SDL_AcquireGPUSwapchainTexture(commands, window->window, &target, &width, &height);
    if (target == nullptr) {
        SDL_CancelGPUCommandBuffer(commands);
        return ok ? SHOWN_LATER : SHOWN_LOST;
    }
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST); // Of its window. Nobody reads them
    SDL_GPUTextureFormat format = SDL_GetGPUSwapchainTextureFormat(gpu->device, window->window);
    ok                          = draw_frame_to(gpu, commands, &frame, target, format, width, height);
    return SDL_SubmitGPUCommandBuffer(commands) && ok ? SHOWN : SHOWN_LOST;
}

bool gpu_read(Gpu *gpu, const Draw *draw, uint8_t *pixels) {
    Frame    frame = draw_frame(draw);
    uint32_t width = frame.width_px, height = frame.height_px, size = width * height * 4;
    if (size == 0) {
        return true;
    }
    SDL_GPUTexture        *target = create_texture(gpu, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, READ_FORMAT, width, height);
    SDL_GPUTransferBuffer *transfer = SDL_CreateGPUTransferBuffer(
        gpu->device, &(SDL_GPUTransferBufferCreateInfo){ .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = size });
    SDL_GPUCommandBuffer *commands =
        target != nullptr && transfer != nullptr ? SDL_AcquireGPUCommandBuffer(gpu->device) : nullptr;
    bool ok = commands != nullptr;
    if (ok) {
        ok                    = draw_frame_to(gpu, commands, &frame, target, READ_FORMAT, width, height);
        SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
        SDL_DownloadFromGPUTexture(pass, &(SDL_GPUTextureRegion){ .texture = target, .w = width, .h = height, .d = 1 },
                                   &(SDL_GPUTextureTransferInfo){ .transfer_buffer = transfer });
        SDL_EndGPUCopyPass(pass);
        SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
        ok                  = fence != nullptr && SDL_WaitForGPUFences(gpu->device, true, &fence, 1) && ok;
        SDL_ReleaseGPUFence(gpu->device, fence);
        const void *mapped = ok ? SDL_MapGPUTransferBuffer(gpu->device, transfer, false) : nullptr;
        ok                 = mapped != nullptr;
        if (ok) {
            memcpy(pixels, mapped, size);
            SDL_UnmapGPUTransferBuffer(gpu->device, transfer);
        }
    }
    SDL_ReleaseGPUTransferBuffer(gpu->device, transfer);
    SDL_ReleaseGPUTexture(gpu->device, target);
    return ok;
}
