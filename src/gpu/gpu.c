#include "gpu/gpu.h"
#include "gpu/shader.h"
#include "kernel/app.h"
#include "platform/sdl.h"

#include <stdlib.h>

static const uint8_t VERTEX_SHADER[] = {
#embed "shaders/canvas_vertex.dxil"
};
static const uint8_t PIXEL_SHADER[] = {
#embed "shaders/canvas_pixel.dxil"
};

constexpr int                  FORMATS_MAX = 4;
constexpr SDL_GPUTextureFormat READ_FORMAT = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
constexpr int                  WRITES_MAX  = 512;
constexpr uint32_t             ROOM_SIZE   = 1 << 20;    // At least, for writes
constexpr uint32_t             PITCH = 64, OFFSET = 512; // In pixels and bytes. Direct3D copies such rows as they are

struct Picture {
    Gpu            *gpu; // nullptr: lost
    App            *app;
    Picture        *next, *previous; // Of the same GPU
    SDL_GPUTexture *texture;
    uint32_t        width, height;
    int             users;
    bool            is_smooth;
    uint64_t        version;
};

// One for each format that a window has had
typedef struct {
    SDL_GPUTextureFormat     format;
    SDL_GPUGraphicsPipeline *pipeline;
} Pipeline;

struct Shader {
    Gpu           *gpu; // nullptr: lost
    App           *app;
    Shader        *next, *previous; // Of the same GPU
    SDL_GPUShader *shader;
    Pipeline       pipelines[FORMATS_MAX];
    size_t         size; // That counts for the app
    int            users;
};

// As in lunette.hlsli
typedef struct {
    float values[SHADER_VALUES_MAX];
    float scale, unused[3];
} ShaderValues;

// What picture_write has given out since the last frame
typedef struct {
    Picture *to;
    uint32_t offset, pitch, x, y, width, height;
} Write;

typedef struct {
    SDL_GPUTransferBuffer *buffer;
    uint8_t               *mapped; // nullptr while there are no writes
    uint32_t               size, used;
    Write                  writes[WRITES_MAX];
    int                    count;
} Room;

struct Gpu {
    SDL_GPUDevice         *device;
    SDL_GPUShader         *vertex_shader, *pixel_shader;
    SDL_GPUSampler        *smooth, *sharp;
    SDL_GPUTexture        *white; // The picture of shapes, one pixel
    bool                   has_video, is_white;
    Pipeline               pipelines[FORMATS_MAX];
    SDL_GPUBuffer         *vertices, *indices;
    SDL_GPUTransferBuffer *transfer;
    uint32_t               vertices_size, indices_size, transfer_size;
    Glyphs                *glyphs;
    Picture               *pictures;
    Shader                *shaders;
    Room                   room;
};

struct GpuWindow {
    App        *app;
    Gpu        *gpu;
    SDL_Window *window;
    bool        is_claimed;
};

// ---- The device

static SDL_GPUShader *create_shader(SDL_GPUDevice *device, SDL_GPUShaderStage stage, const uint8_t *code, size_t size,
                                    const char *entry, uint32_t uniforms) {
    bool is_vertex = stage == SDL_GPU_SHADERSTAGE_VERTEX;
    return SDL_CreateGPUShader(device, &(SDL_GPUShaderCreateInfo){ .code                = code,
                                                                   .code_size           = size,
                                                                   .entrypoint          = entry,
                                                                   .format              = SDL_GPU_SHADERFORMAT_DXIL,
                                                                   .stage               = stage,
                                                                   .num_samplers        = is_vertex ? 0 : 1,
                                                                   .num_uniform_buffers = uniforms });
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

static SDL_GPUSampler *create_sampler(const Gpu *gpu, SDL_GPUFilter filter) {
    return SDL_CreateGPUSampler(
        gpu->device, &(SDL_GPUSamplerCreateInfo){ .min_filter     = filter,
                                                  .mag_filter     = filter,
                                                  .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
                                                  .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE });
}

static bool set_up(Gpu *gpu) {
    // SDL keeps the screen on otherwise, which only the app should decide
    SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");
    SDL_SetHint(SDL_HINT_TIMER_RESOLUTION, "0"); // Nor should it wake the PC a thousand times each second
    gpu->has_video = sdl_start(SDL_INIT_VIDEO);
    gpu->device    = gpu->has_video ? SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXIL, false, "direct3d12") : nullptr;
    if (gpu->device == nullptr) {
        return false;
    }
    gpu->vertex_shader =
        create_shader(gpu->device, SDL_GPU_SHADERSTAGE_VERTEX, VERTEX_SHADER, sizeof(VERTEX_SHADER), "vertex_main", 1);
    gpu->pixel_shader =
        create_shader(gpu->device, SDL_GPU_SHADERSTAGE_FRAGMENT, PIXEL_SHADER, sizeof(PIXEL_SHADER), "pixel_main", 0);
    gpu->smooth = create_sampler(gpu, SDL_GPU_FILTER_LINEAR);
    gpu->sharp  = create_sampler(gpu, SDL_GPU_FILTER_NEAREST);
    gpu->glyphs = glyphs_create(gpu);
    // It is filled by the first frame, by clearing it
    gpu->white =
        create_texture(gpu, SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, READ_FORMAT, 1, 1);
    return gpu->vertex_shader != nullptr && gpu->pixel_shader != nullptr && gpu->smooth != nullptr &&
           gpu->sharp != nullptr && gpu->white != nullptr && gpu->glyphs != nullptr;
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

Glyphs *gpu_glyphs(const Gpu *gpu) {
    return gpu->glyphs;
}

// ---- Pictures

Picture *picture_create(Gpu *gpu, App *app, uint32_t width, uint32_t height, bool smooth) {
    size_t size = (size_t)width * height * 4;
    if (app != nullptr && !app_count(app, size)) {
        return nullptr;
    }
    Picture *picture = calloc(1, sizeof(*picture));
    if (picture != nullptr) {
        picture->texture = create_texture(gpu, SDL_GPU_TEXTUREUSAGE_SAMPLER, READ_FORMAT, width, height);
    }
    if (picture == nullptr || picture->texture == nullptr) {
        free(picture);
        if (app != nullptr) {
            app_uncount(app, size);
        }
        return nullptr;
    }
    picture->gpu       = gpu;
    picture->app       = app;
    picture->width     = width;
    picture->height    = height;
    picture->is_smooth = smooth;
    picture->users     = 1;
    picture->next      = gpu->pictures;
    if (gpu->pictures != nullptr) {
        gpu->pictures->previous = picture;
    }
    gpu->pictures = picture;
    return picture;
}

Picture *picture_hold(Picture *picture) {
    picture->users++;
    return picture;
}

static void leave_gpu(Picture *picture) {
    Gpu *gpu = picture->gpu;
    if (picture->previous != nullptr) {
        picture->previous->next = picture->next;
    } else {
        gpu->pictures = picture->next;
    }
    if (picture->next != nullptr) {
        picture->next->previous = picture->previous;
    }
    SDL_ReleaseGPUTexture(gpu->device, picture->texture);
    picture->texture = nullptr;
    picture->gpu     = nullptr;
}

void picture_release(Picture *picture) {
    if (picture == nullptr || --picture->users > 0) {
        return;
    }
    if (picture->gpu != nullptr) {
        leave_gpu(picture);
    }
    if (picture->app != nullptr) {
        app_uncount(picture->app, (size_t)picture->width * picture->height * 4);
    }
    free(picture);
}

uint32_t picture_width(const Picture *picture) {
    return picture->width;
}

uint32_t picture_height(const Picture *picture) {
    return picture->height;
}

uint64_t picture_version(const Picture *picture) {
    return picture->version;
}

bool picture_is_lost(const Picture *picture) {
    return picture->gpu == nullptr;
}

static void drop_writes(Room *room) {
    for (int i = 0; i < room->count; i++) {
        picture_release(room->writes[i].to);
    }
    room->count = 0;
    room->used  = 0;
}

static void lose_pictures(Gpu *gpu) {
    if (gpu->room.mapped != nullptr) {
        SDL_UnmapGPUTransferBuffer(gpu->device, gpu->room.buffer);
    }
    drop_writes(&gpu->room);
    SDL_ReleaseGPUTransferBuffer(gpu->device, gpu->room.buffer);
    while (gpu->pictures != nullptr) {
        leave_gpu(gpu->pictures);
    }
}

static void send_writes(Gpu *gpu, SDL_GPUCommandBuffer *commands) {
    Room *room = &gpu->room;
    if (room->mapped == nullptr) {
        return;
    }
    SDL_UnmapGPUTransferBuffer(gpu->device, room->buffer);
    room->mapped          = nullptr;
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
    for (int i = 0; i < room->count; i++) {
        const Write *write = &room->writes[i];
        SDL_UploadToGPUTexture(
            pass, &(SDL_GPUTextureTransferInfo){ room->buffer, write->offset, write->pitch, write->height },
            &(SDL_GPUTextureRegion){ .texture = write->to->texture,
                                     .x       = write->x,
                                     .y       = write->y,
                                     .w       = write->width,
                                     .h       = write->height,
                                     .d       = 1 },
            false);
    }
    SDL_EndGPUCopyPass(pass);
    drop_writes(room);
}

// So that many writes without a frame do not need more and more memory
static bool have_room(Gpu *gpu, uint32_t needed) {
    Room *room = &gpu->room;
    if (room->count == WRITES_MAX || needed > room->size - room->used) {
        SDL_GPUCommandBuffer *commands = room->count > 0 ? SDL_AcquireGPUCommandBuffer(gpu->device) : nullptr;
        if (commands != nullptr) {
            send_writes(gpu, commands);
            SDL_SubmitGPUCommandBuffer(commands);
        } else if (room->count > 0) {
            return false;
        }
    }
    if (needed > room->size) {
        SDL_ReleaseGPUTransferBuffer(gpu->device, room->buffer);
        room->size   = needed > ROOM_SIZE ? needed : ROOM_SIZE;
        room->buffer = SDL_CreateGPUTransferBuffer(
            gpu->device,
            &(SDL_GPUTransferBufferCreateInfo){ .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = room->size });
        room->size = room->buffer != nullptr ? room->size : 0;
    }
    if (room->buffer != nullptr && room->mapped == nullptr) {
        room->mapped = SDL_MapGPUTransferBuffer(gpu->device, room->buffer, true);
    }
    return room->mapped != nullptr;
}

uint8_t *picture_write(Picture *picture, uint32_t x, uint32_t y, uint32_t width, uint32_t height, size_t *pitch) {
    Gpu     *gpu    = picture->gpu;
    uint32_t row    = (width + PITCH - 1) / PITCH * PITCH;
    uint64_t needed = ((uint64_t)row * height * 4 + OFFSET - 1) / OFFSET * OFFSET;
    if (gpu == nullptr || needed > UINT32_MAX || !have_room(gpu, (uint32_t)needed)) {
        return nullptr;
    }
    Room *room                  = &gpu->room;
    room->writes[room->count++] = (Write){ picture_hold(picture), room->used, row, x, y, width, height };
    uint8_t *memory             = room->mapped + room->used;
    room->used += (uint32_t)needed;
    *pitch = (size_t)row * 4;
    picture->version++;
    return memory;
}

static SDL_GPUGraphicsPipeline *create_pipeline(const Gpu *gpu, SDL_GPUShader *pixel_shader,
                                                SDL_GPUTextureFormat format) {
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
                         .fragment_shader    = pixel_shader,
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
static SDL_GPUGraphicsPipeline *pipeline_for(const Gpu *gpu, SDL_GPUShader *pixel_shader,
                                             Pipeline pipelines[static FORMATS_MAX], SDL_GPUTextureFormat format) {
    for (int i = 0; i < FORMATS_MAX; i++) {
        if (pipelines[i].pipeline == nullptr) {
            pipelines[i] = (Pipeline){ format, create_pipeline(gpu, pixel_shader, format) };
        }
        if (pipelines[i].format == format) {
            return pipelines[i].pipeline;
        }
    }
    return nullptr;
}

static void release_pipelines(const Gpu *gpu, const Pipeline pipelines[static FORMATS_MAX]) {
    for (int i = 0; i < FORMATS_MAX; i++) {
        SDL_ReleaseGPUGraphicsPipeline(gpu->device, pipelines[i].pipeline);
    }
}

// ---- Shaders of apps

static void take_from_gpu(Shader *shader) {
    Gpu *gpu                                                                 = shader->gpu;
    *(shader->previous != nullptr ? &shader->previous->next : &gpu->shaders) = shader->next;
    if (shader->next != nullptr) {
        shader->next->previous = shader->previous;
    }
    release_pipelines(gpu, shader->pipelines);
    SDL_ReleaseGPUShader(gpu->device, shader->shader);
    shader->shader = nullptr;
    shader->gpu    = nullptr;
}

Shader *shader_create(Gpu *gpu, App *app, const void *file, size_t size, Error *error) {
    if (!shader_check(file, size, error)) {
        return nullptr;
    }
    Shader *shader = app_allocate(app, sizeof(*shader));
    if (shader == nullptr || !app_count(app, size)) {
        app_free(app, shader, sizeof(*shader));
        error_set(error, "no_memory", "load a shader", "no memory");
        return nullptr;
    }
    *shader = (Shader){ .gpu = gpu, .app = app, .size = size, .users = 1, .next = gpu->shaders };
    if (gpu->shaders != nullptr) {
        gpu->shaders->previous = shader;
    }
    gpu->shaders   = shader;
    shader->shader = create_shader(gpu->device, SDL_GPU_SHADERSTAGE_FRAGMENT, file, size, "main", 1);
    // Direct3D looks at it only now. Nearly all windows have this format, so the first frame does not wait for it
    if (shader->shader == nullptr ||
        pipeline_for(gpu, shader->shader, shader->pipelines, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM) == nullptr) {
        error_set(error, "invalid", "load a shader", "Direct3D does not take it: %s", SDL_GetError());
        shader_release(shader);
        return nullptr;
    }
    return shader;
}

Shader *shader_hold(Shader *shader) {
    shader->users++;
    return shader;
}

void shader_release(Shader *shader) {
    if (shader == nullptr || --shader->users > 0) {
        return;
    }
    if (shader->gpu != nullptr) {
        take_from_gpu(shader);
    }
    app_uncount(shader->app, shader->size);
    app_free(shader->app, shader, sizeof(*shader));
}

bool shader_is_lost(const Shader *shader) {
    return shader->gpu == nullptr;
}

void gpu_destroy(Gpu *gpu) {
    if (gpu == nullptr) {
        return;
    }
    glyphs_destroy(gpu->glyphs);
    if (gpu->device != nullptr) {
        SDL_WaitForGPUIdle(gpu->device);
        lose_pictures(gpu);
        while (gpu->shaders != nullptr) {
            take_from_gpu(gpu->shaders);
        }
        release_pipelines(gpu, gpu->pipelines);
        SDL_ReleaseGPUBuffer(gpu->device, gpu->vertices);
        SDL_ReleaseGPUBuffer(gpu->device, gpu->indices);
        SDL_ReleaseGPUTransferBuffer(gpu->device, gpu->transfer);
        SDL_ReleaseGPUTexture(gpu->device, gpu->white);
        SDL_ReleaseGPUSampler(gpu->device, gpu->smooth);
        SDL_ReleaseGPUSampler(gpu->device, gpu->sharp);
        SDL_ReleaseGPUShader(gpu->device, gpu->vertex_shader);
        SDL_ReleaseGPUShader(gpu->device, gpu->pixel_shader);
        SDL_DestroyGPUDevice(gpu->device);
    }
    if (gpu->has_video) {
        sdl_stop(SDL_INIT_VIDEO);
    }
    free(gpu);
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

typedef struct {
    SDL_GPUCommandBuffer *commands;
    SDL_GPURenderPass    *pass;
    SDL_GPUTextureFormat  format;
    uint32_t              width, height;
} Target;

// False if what it draws has to be left out. `look` 0: without a shader of the app
static bool set_look(Gpu *gpu, const Target *target, const Frame *frame, uint32_t look) {
    Shader                  *shader   = look > 0 ? frame->looks[look - 1].shader : nullptr;
    SDL_GPUGraphicsPipeline *pipeline = nullptr;
    if (shader == nullptr) {
        pipeline = pipeline_for(gpu, gpu->pixel_shader, gpu->pipelines, target->format);
    } else if (shader->gpu == gpu) {
        ShaderValues values = { .scale = frame->scale };
        memcpy(values.values, frame->looks[look - 1].values, sizeof(values.values));
        SDL_PushGPUFragmentUniformData(target->commands, 0, &values, sizeof(values));
        pipeline = pipeline_for(gpu, shader->shader, shader->pipelines, target->format);
    }
    if (pipeline != nullptr) {
        SDL_BindGPUGraphicsPipeline(target->pass, pipeline);
    }
    return pipeline != nullptr;
}

static void draw_batches(Gpu *gpu, const Target *target, const Frame *frame) {
    SDL_GPURenderPass *pass = target->pass;
    uint32_t           look = 0;
    bool               ok   = set_look(gpu, target, frame, look);
    SDL_BindGPUVertexBuffers(pass, 0, &(SDL_GPUBufferBinding){ .buffer = gpu->vertices }, 1);
    SDL_BindGPUIndexBuffer(pass, &(SDL_GPUBufferBinding){ .buffer = gpu->indices }, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    for (size_t i = 0; i < frame->batch_count; i++) {
        const Batch *batch = &frame->batches[i];
        SDL_Rect     clip  = { batch->clip.left, batch->clip.top, SDL_min(batch->clip.right, (int)target->width),
                               SDL_min(batch->clip.bottom, (int)target->height) };
        clip.w -= clip.x;
        clip.h -= clip.y;
        const Picture *picture = batch->picture;
        bool           is_lost = picture != nullptr && picture->gpu != gpu;
        if (batch->look != look) {
            look = batch->look;
            ok   = set_look(gpu, target, frame, look);
        }
        if (clip.w > 0 && clip.h > 0 && !is_lost && ok) { // The window can be smaller by now
            SDL_BindGPUFragmentSamplers(
                pass, 0,
                &(SDL_GPUTextureSamplerBinding){ picture != nullptr ? picture->texture : gpu->white,
                                                 picture == nullptr || picture->is_smooth ? gpu->smooth : gpu->sharp },
                1);
            SDL_SetGPUScissor(pass, &clip);
            SDL_DrawGPUIndexedPrimitives(pass, batch->count, 1, batch->first, 0, 0);
        }
    }
}

static bool draw_frame_to(Gpu *gpu, SDL_GPUCommandBuffer *commands, const Frame *frame, SDL_GPUTexture *target,
                          SDL_GPUTextureFormat format, uint32_t width, uint32_t height) {
    if (pipeline_for(gpu, gpu->pixel_shader, gpu->pipelines, format) == nullptr ||
        (frame->batch_count > 0 && !upload_frame(gpu, commands, frame))) {
        return false;
    }
    send_writes(gpu, commands);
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
        draw_batches(gpu, &(Target){ commands, pass, format, width, height }, frame);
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
