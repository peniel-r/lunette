// What users of the Windows Runtime share. The headers of our compilers lack its interfaces, so each user declares the
// tables that it needs. All members have to be there, in the order of the interface; `unused` stands for those that are
// not called. From brim.
#ifndef LUNETTE_WINRT_H
#define LUNETTE_WINRT_H

#include <roapi.h>
#include <windows.h>
#include <winstring.h>

#define INSPECTABLE(Type)                                                                                              \
    HRESULT(WINAPI *QueryInterface)(Type *, REFIID, void **);                                                          \
    ULONG(WINAPI *AddRef)(Type *);                                                                                     \
    ULONG(WINAPI *Release)(Type *);                                                                                    \
    void *unused_inspectable[3]

#define RELEASE(object)                                                                                                \
    do {                                                                                                               \
        if ((object) != nullptr) {                                                                                     \
            (object)->lpVtbl->Release(object);                                                                         \
            (object) = nullptr;                                                                                        \
        }                                                                                                              \
    } while (0)

// The static members of a class
HRESULT winrt_factory(const wchar_t *class_name, const GUID *id, void **factory);
// A new object of a class that needs nothing for it, as this interface
HRESULT winrt_create(const wchar_t *class_name, const GUID *id, void **object);

#endif
