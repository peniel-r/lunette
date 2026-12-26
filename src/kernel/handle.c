#include "kernel/handle.h"

#include <stdlib.h>

typedef struct HandleSlot {
    void             *object;
    const ObjectType *type;        // nullptr: free
    void (*destroy)(void *object); // nullptr: that of the type
    uint32_t generation;
    uint32_t older, newer; // Indexes plus one. In a free slot `older` is the next free one
} HandleSlot;

constexpr uint32_t CAPACITY_MAX = 1 << 24;

static HandleSlot *find(const Handles *handles, Handle handle) {
    if (handle.index >= handles->capacity) {
        return nullptr;
    }
    HandleSlot *slot = &handles->slots[handle.index];
    return slot->type != nullptr && slot->generation == handle.generation ? slot : nullptr;
}

static bool grow(Handles *handles) {
    uint32_t    capacity = handles->capacity > 0 ? handles->capacity * 2 : 64;
    HandleSlot *slots    = capacity <= CAPACITY_MAX ? realloc(handles->slots, capacity * sizeof(HandleSlot)) : nullptr;
    if (slots == nullptr) {
        return false;
    }
    for (uint32_t i = capacity; i-- > handles->capacity;) {
        slots[i]      = (HandleSlot){ .older = handles->free };
        handles->free = i + 1;
    }
    handles->slots    = slots;
    handles->capacity = capacity;
    return true;
}

bool handles_add(Handles *handles, const ObjectType *type, void *object, Handle *handle) {
    return handles_add_with(handles, type, object, nullptr, handle);
}

bool handles_add_with(Handles *handles, const ObjectType *type, void *object, void (*destroy)(void *), Handle *handle) {
    if (handles->free == 0 && !grow(handles)) {
        return false;
    }
    uint32_t    index = handles->free - 1;
    HandleSlot *slot  = &handles->slots[index];
    handles->free     = slot->older;
    slot->object      = object;
    slot->type        = type;
    slot->destroy     = destroy;
    slot->generation++; // Never 0: a slot is not used again after its last generation
    slot->older = handles->newest;
    slot->newer = 0;
    if (handles->newest != 0) {
        handles->slots[handles->newest - 1].newer = index + 1;
    }
    handles->newest = index + 1;
    handles->count++;
    *handle = (Handle){ index, slot->generation };
    return true;
}

void *handles_get(const Handles *handles, Handle handle, const ObjectType *type) {
    const HandleSlot *slot = find(handles, handle);
    return slot != nullptr && slot->type == type ? slot->object : nullptr;
}

static bool take_out(Handles *handles, Handle handle, bool is_dropped) {
    HandleSlot *slot = find(handles, handle);
    if (slot == nullptr) {
        return false;
    }
    const ObjectType *type   = slot->type;
    void             *object = slot->object;
    void (*destroy)(void *)  = slot->destroy != nullptr              ? slot->destroy
                               : is_dropped && type->drop != nullptr ? type->drop
                                                                     : type->destroy;
    if (slot->older != 0) {
        handles->slots[slot->older - 1].newer = slot->newer;
    }
    if (slot->newer != 0) {
        handles->slots[slot->newer - 1].older = slot->older;
    } else {
        handles->newest = slot->older;
    }
    slot->object = nullptr;
    slot->type   = nullptr;
    if (slot->generation < UINT32_MAX) {
        slot->older   = handles->free;
        handles->free = handle.index + 1;
    }
    handles->count--;
    // Last: it may close or add others, which can move the slots
    destroy(object);
    return true;
}

bool handles_close(Handles *handles, Handle handle) {
    return take_out(handles, handle, false);
}

bool handles_drop(Handles *handles, Handle handle) {
    return take_out(handles, handle, true);
}

void handles_close_all(Handles *handles) {
    while (handles->newest != 0) {
        uint32_t index = handles->newest - 1;
        handles_close(handles, (Handle){ index, handles->slots[index].generation });
    }
    free(handles->slots);
    *handles = (Handles){};
}
