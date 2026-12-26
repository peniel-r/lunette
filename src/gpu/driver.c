#define COBJMACROS
#include "gpu/driver.h"

#include <d3d12.h>
#include <dxgi1_6.h>
#include <stdlib.h>

struct Driver {
    HWND          target;
    UINT          message;
    HANDLE        thread;
    HMODULE       library;
    ID3D12Device *device; // Windows gives the same one to all who ask, so SDL does not have to start another
};

// As in SDL's unknown.h, which its own code needs as well
static const IID FACTORY_ID = { 0xc1b6694f, 0xff09, 0x44a9, { 0xb0, 0x3c, 0x77, 0x90, 0x0a, 0x0a, 0x1d, 0x17 } };
static const IID ADAPTER_ID = { 0x29038f61, 0x3839, 0x4626, { 0x91, 0xfd, 0x08, 0x68, 0x79, 0x01, 0x1a, 0x05 } };
static const IID DEVICE_ID  = { 0x189819f1, 0x1db6, 0x4b57, { 0xbe, 0x54, 0x18, 0x21, 0x33, 0x9b, 0x85, 0xf7 } };

typedef HRESULT(WINAPI *CreateDevice)(IUnknown *, D3D_FEATURE_LEVEL, REFIID, void **);

// The one that SDL takes: of two, the faster one
static IDXGIAdapter1 *find_adapter(void) {
    IDXGIFactory6 *factory = nullptr;
    IDXGIAdapter1 *adapter = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(&FACTORY_ID, (void **)&factory))) {
        IDXGIFactory6_EnumAdapterByGpuPreference(factory, 0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, &ADAPTER_ID,
                                                 (void **)&adapter);
        IDXGIFactory6_Release(factory);
    }
    return adapter;
}

static void open(Driver *driver) {
    driver->library        = LoadLibraryExW(L"d3d12.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    CreateDevice   create  = driver->library != nullptr
                                 ? (CreateDevice)(void *)GetProcAddress(driver->library, "D3D12CreateDevice")
                                 : nullptr;
    IDXGIAdapter1 *adapter = create != nullptr ? find_adapter() : nullptr;
    if (adapter != nullptr) {
        create((IUnknown *)adapter, D3D_FEATURE_LEVEL_11_0, &DEVICE_ID, (void **)&driver->device);
        IDXGIAdapter1_Release(adapter);
    }
}

static DWORD WINAPI load(void *user) {
    Driver *driver = user;
    open(driver);
    PostMessageW(driver->target, driver->message, 0, (LPARAM)driver);
    return 0;
}

Driver *driver_open(void) {
    Driver *driver = calloc(1, sizeof(*driver));
    if (driver != nullptr) {
        open(driver);
    }
    return driver;
}

Driver *driver_load(HWND target, UINT message) {
    Driver *driver = calloc(1, sizeof(*driver));
    if (driver != nullptr) {
        driver->target  = target;
        driver->message = message;
        driver->thread  = CreateThread(nullptr, 0, load, driver, 0, nullptr);
    }
    if (driver == nullptr || driver->thread == nullptr) {
        free(driver);
        return nullptr;
    }
    return driver;
}

void driver_release(Driver *driver) {
    if (driver == nullptr) {
        return;
    }
    if (driver->thread != nullptr) {
        WaitForSingleObject(driver->thread, INFINITE);
        CloseHandle(driver->thread);
    }
    if (driver->device != nullptr) {
        ID3D12Device_Release(driver->device);
    }
    if (driver->library != nullptr) {
        FreeLibrary(driver->library);
    }
    free(driver);
}
