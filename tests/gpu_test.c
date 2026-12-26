// What the GPU draws, read back from it. Nothing appears on the screen
#include "test.h"

#include <SDL3/SDL.h>

static bool read_red(SDL_GPUDevice *device, uint8_t pixels[static 64]) {
    SDL_GPUTexture *texture = SDL_CreateGPUTexture(
        device, &(SDL_GPUTextureCreateInfo){ .type                 = SDL_GPU_TEXTURETYPE_2D,
                                             .format               = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                             .usage                = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
                                             .width                = 4,
                                             .height               = 4,
                                             .layer_count_or_depth = 1,
                                             .num_levels           = 1 });
    SDL_GPUTransferBuffer *transfer = SDL_CreateGPUTransferBuffer(
        device, &(SDL_GPUTransferBufferCreateInfo){ .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = 64 });
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(device);
    bool                  ok       = texture != nullptr && transfer != nullptr && commands != nullptr;
    if (ok) {
        SDL_GPUColorTargetInfo target = { .texture     = texture,
                                          .clear_color = { 1, 0, 0, 1 },
                                          .load_op     = SDL_GPU_LOADOP_CLEAR,
                                          .store_op    = SDL_GPU_STOREOP_STORE };
        SDL_EndGPURenderPass(SDL_BeginGPURenderPass(commands, &target, 1, nullptr));
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
        SDL_DownloadFromGPUTexture(copy, &(SDL_GPUTextureRegion){ .texture = texture, .w = 4, .h = 4, .d = 1 },
                                   &(SDL_GPUTextureTransferInfo){ .transfer_buffer = transfer });
        SDL_EndGPUCopyPass(copy);
        SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
        ok                  = fence != nullptr && SDL_WaitForGPUFences(device, true, &fence, 1);
        SDL_ReleaseGPUFence(device, fence);
        const uint8_t *mapped = ok ? SDL_MapGPUTransferBuffer(device, transfer, false) : nullptr;
        ok                    = mapped != nullptr;
        if (ok) {
            memcpy(pixels, mapped, 64);
            SDL_UnmapGPUTransferBuffer(device, transfer);
        }
    }
    SDL_ReleaseGPUTransferBuffer(device, transfer);
    SDL_ReleaseGPUTexture(device, texture);
    return ok;
}

static void check_device(void) {
    uint8_t        pixels[64] = {};
    SDL_GPUDevice *device     = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXIL, false, "direct3d12");
    check(device != nullptr, "there is a device for Direct3D 12", SDL_GetError());
    bool ok = device != nullptr && read_red(device, pixels);
    for (int i = 0; i < 64; i += 4) {
        ok = ok && memcmp(&pixels[i], (uint8_t[]){ 255, 0, 0, 255 }, 4) == 0;
    }
    check(ok, "what it draws can be read back", SDL_GetError());
    SDL_DestroyGPUDevice(device);
}

int main(void) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    check(SDL_InitSubSystem(SDL_INIT_VIDEO), "SDL starts", SDL_GetError());
    check_device();
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return test_end();
}
