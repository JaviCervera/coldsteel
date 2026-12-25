#ifndef B3D_CORE_ARENA_H
#define B3D_CORE_ARENA_H

/*
 * arena.h - fixed bump allocator.
 *
 * The backing buffer is caller-owned. Allocation is pointer-bump only;
 * arena_reset() releases everything at once. Alignment must be a power of
 * two. Failed allocations return NULL and leave the arena unchanged.
 */

#include "core/types.h"

typedef struct {
    u8_t *data;
    int capacity;
    int used;
} arena;

void arena_init(arena *a, void *data, int capacity);
void arena_reset(arena *a);
void *arena_alloc(arena *a, int size, int alignment);

#endif /* B3D_CORE_ARENA_H */
