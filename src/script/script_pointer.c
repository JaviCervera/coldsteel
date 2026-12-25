#include "script_pointer.h"

#include <stdlib.h>

static void **g_pointers;
static unsigned int g_count;
static unsigned int g_capacity;

unsigned int script_pointer_intern(void *pointer)
{
    unsigned int i;

    if (pointer == 0) {
        return 0;
    }
    for (i = 0; i < g_count; i++) {
        if (g_pointers[i] == pointer) {
            return i + 1;
        }
    }
    if (g_count == g_capacity) {
        unsigned int capacity = g_capacity == 0 ? 64u : g_capacity * 2u;
        void **grown;
        if (capacity < g_capacity) {
            return 0;
        }
        grown = (void **)realloc(g_pointers, (size_t)capacity * sizeof(void *));
        if (grown == 0) {
            return 0;
        }
        g_pointers = grown;
        g_capacity = capacity;
    }
    g_pointers[g_count] = pointer;
    g_count++;
    return g_count;
}

void *script_pointer_resolve(unsigned int handle)
{
    if (handle == 0 || handle > g_count) {
        return 0;
    }
    return g_pointers[handle - 1];
}

void script_pointer_reset(void)
{
    free(g_pointers);
    g_pointers = 0;
    g_count = 0;
    g_capacity = 0;
}
