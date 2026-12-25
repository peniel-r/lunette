#include "platform/winrt.h"

#include <wchar.h>

HRESULT winrt_factory(const wchar_t *class_name, const GUID *id, void **factory) {
    HSTRING_HEADER header;
    HSTRING        name = nullptr; // Refers to `class_name`, so it is not deleted
    *factory            = nullptr;
    HRESULT result      = WindowsCreateStringReference(class_name, (UINT32)wcslen(class_name), &header, &name);
    return SUCCEEDED(result) ? RoGetActivationFactory(name, id, factory) : result;
}

HRESULT winrt_create(const wchar_t *class_name, const GUID *id, void **object) {
    HSTRING_HEADER header;
    HSTRING        name = nullptr;
    IInspectable  *made = nullptr;
    *object             = nullptr;
    HRESULT result      = WindowsCreateStringReference(class_name, (UINT32)wcslen(class_name), &header, &name);
    result              = SUCCEEDED(result) ? RoActivateInstance(name, &made) : result;
    if (SUCCEEDED(result)) {
        result = made->lpVtbl->QueryInterface(made, id, object);
        made->lpVtbl->Release(made);
    }
    return result;
}
