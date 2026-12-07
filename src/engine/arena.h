#pragma once

#include "engine/base.h"

#include <array>
#include <deque>
#include <type_traits>
#include <vector>

namespace ol {

// Large streamed arenas grow in contiguous pages without moving live objects
// when another page is added. Slots stay dense for iteration and swap-remove.
template <typename T>
struct ArenaPages {
    static constexpr size_t page_size = sizeof(T) > 65536 ? 1 : (sizeof(T) > 2048 ? 16 : 256);
    std::deque<std::array<T, page_size>> pages;

    T& operator[](size_t slot) { return pages[slot / page_size][slot % page_size]; }
    const T& operator[](size_t slot) const { return pages[slot / page_size][slot % page_size]; }
};

template <u32 CAP, typename T, bool paged = false>
struct Arena {
    using Index = std::conditional_t<paged, std::vector<u32>, std::array<u32, CAP>>;
    std::conditional_t<paged, ArenaPages<T>, std::array<T, CAP>> data{};
    Index slot_of_id{};
    Index id_of_slot{};
    Index free_ids{};
    u32 count = 0;
    u32 next_id = 0;
    u32 free_count = 0;
};

template <u32 CAP, typename T, bool paged>
void arena_clear(Arena<CAP, T, paged>* arena) {
    arena->count = 0;
    arena->next_id = 0;
    arena->free_count = 0;
    if constexpr (paged) {
        arena->data.pages.clear();
        arena->slot_of_id.clear();
        arena->id_of_slot.clear();
        arena->free_ids.clear();
    }
}

template <u32 CAP, typename T, bool paged>
u32 arena_reserve(Arena<CAP, T, paged>* arena) {
    if (arena->count >= CAP || (!arena->free_count && arena->next_id >= CAP)) return invalid_id;
    if constexpr (paged) {
        if (arena->count == arena->data.pages.size() * ArenaPages<T>::page_size) {
            arena->data.pages.emplace_back();
        }
        if (!arena->free_count && arena->next_id == arena->slot_of_id.size()) {
            arena->slot_of_id.push_back(invalid_id);
            arena->id_of_slot.push_back(invalid_id);
            arena->free_ids.push_back(invalid_id);
        }
    }

    u32 id = invalid_id;
    if (arena->free_count > 0) {
        id = arena->free_ids[--arena->free_count];
    } else {
        id = arena->next_id++;
        if (id >= CAP) return invalid_id;
    }

    const u32 slot = arena->count++;
    arena->id_of_slot[slot] = id;
    arena->slot_of_id[id] = slot;
    return id;
}

template <u32 CAP, typename T, bool paged>
u32 arena_acquire(Arena<CAP, T, paged>* arena, const T& value) {
    const u32 id = arena_reserve(arena);
    if (id_valid(id)) arena->data[arena->count - 1] = value;
    return id;
}

template <u32 CAP, typename T, bool paged>
bool arena_has(const Arena<CAP, T, paged>* arena, u32 id) {
    return id < arena->next_id && arena->slot_of_id[id] != invalid_id;
}

template <u32 CAP, typename T, bool paged>
T* arena_get(Arena<CAP, T, paged>* arena, u32 id) {
    if (!arena_has(arena, id)) return nullptr;
    return &arena->data[arena->slot_of_id[id]];
}

template <u32 CAP, typename T, bool paged>
const T* arena_get(const Arena<CAP, T, paged>* arena, u32 id) {
    if (!arena_has(arena, id)) return nullptr;
    return &arena->data[arena->slot_of_id[id]];
}

template <u32 CAP, typename T, bool paged>
u32 arena_id_at_slot(const Arena<CAP, T, paged>* arena, u32 slot) {
    return slot < arena->count ? arena->id_of_slot[slot] : invalid_id;
}

template <u32 CAP, typename T, bool paged>
bool arena_remove(Arena<CAP, T, paged>* arena, u32 id) {
    if (!arena_has(arena, id)) return false;

    const u32 slot = arena->slot_of_id[id];
    const u32 last_slot = arena->count - 1;

    if (slot != last_slot) {
        arena->data[slot] = arena->data[last_slot];
        const u32 moved_id = arena->id_of_slot[last_slot];
        arena->id_of_slot[slot] = moved_id;
        arena->slot_of_id[moved_id] = slot;
    }

    arena->slot_of_id[id] = invalid_id;
    arena->id_of_slot[last_slot] = invalid_id;
    arena->free_ids[arena->free_count++] = id;
    arena->count--;
    if constexpr (paged) {
        // Keep one spare page for a moving stream boundary and give memory
        // back as the player reduces the view distance.
        const size_t used = (arena->count + ArenaPages<T>::page_size - 1) / ArenaPages<T>::page_size;
        if (arena->data.pages.size() > used + 1) arena->data.pages.pop_back();
    }
    return true;
}

} // namespace ol
