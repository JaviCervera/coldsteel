/*
 * arena.c - fixed bump allocator.
 */

#include "core/arena.h"

void arena_init(arena *a, void *data, int capacity)
{
    if (a == 0) {
        return;
    }
    a->data = (u8_t *)data;
    a->capacity = capacity > 0 ? capacity : 0;
    a->used = 0;
}

void arena_reset(arena *a)
{
    if (a != 0) {
        a->used = 0;
    }
}

void *arena_alloc(arena *a, int size, int alignment)
{
    int start;
    int padded;

    if (a == 0 || a->data == 0 || size < 0 ||
        alignment <= 0 || (alignment & (alignment - 1)) != 0) {
        return 0;
    }
    start = (a->used + alignment - 1) & ~(alignment - 1);
    if (start < a->used || size > a->capacity - start) {
        return 0;
    }
    padded = start + size;
    if (padded < start) {
        return 0;
    }
    a->used = padded;
    return a->data + start;
}
