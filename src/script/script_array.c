/*
 * script_array.c - SteelBasic Dim array storage.
 */

#include "script_array.h"

#include <string.h>

#include "script_object.h"
#include "script_string.h"

typedef struct {
    int used;
    int kind;
    int dims;
    int sizes[SCRIPT_ARRAY_DIMS];
    int offset;
    int count;
} array_slot;

static array_slot g_arrays[SCRIPT_ARRAYS_MAX];
static i32_t g_cells[SCRIPT_ARRAY_CELLS];
static u8_t g_cell_used[SCRIPT_ARRAY_CELLS];
static int g_failed;

void script_array_init(void)
{
    int i;

    for (i = 0; i < SCRIPT_ARRAYS_MAX; i++) {
        if (g_arrays[i].used) {
            int j;

            for (j = 0; j < g_arrays[i].count; j++) {
                int cell_index = g_arrays[i].offset + j;

                if (cell_index >= 0 && cell_index < SCRIPT_ARRAY_CELLS) {
                    if (g_arrays[i].kind == SCRIPT_VALUE_STRING) {
                        script_string_release((int)g_cells[cell_index]);
                    } else if (g_arrays[i].kind == SCRIPT_VALUE_OBJECT) {
                        script_object_release((int)g_cells[cell_index]);
                    }
                }
            }
        }
    }
    memset(g_arrays, 0, sizeof(g_arrays));
    memset(g_cells, 0, sizeof(g_cells));
    memset(g_cell_used, 0, sizeof(g_cell_used));
    g_failed = 0;
    for (i = 0; i < SCRIPT_ARRAYS_MAX; i++) {
        g_arrays[i].offset = -1;
    }
}

static array_slot *array_from_handle(int handle)
{
    if (handle <= 0 || handle > SCRIPT_ARRAYS_MAX) {
        return 0;
    }
    return g_arrays[handle - 1].used ? &g_arrays[handle - 1] : 0;
}

static void release_cells(array_slot *array)
{
    int i;

    if (array->offset < 0) {
        return;
    }
    for (i = 0; i < array->count; i++) {
        if (array->kind == SCRIPT_VALUE_STRING) {
            script_string_release((int)g_cells[array->offset + i]);
        } else if (array->kind == SCRIPT_VALUE_OBJECT) {
            script_object_release((int)g_cells[array->offset + i]);
        }
        g_cells[array->offset + i] = 0;
        g_cell_used[array->offset + i] = 0;
    }
    array->offset = -1;
    array->count = 0;
}

static int allocate_cells(array_slot *array, int count)
{
    int start;
    int i;

    if (count <= 0 || count > SCRIPT_ARRAY_CELLS) {
        return 0;
    }
    for (start = 0; start <= SCRIPT_ARRAY_CELLS - count; start++) {
        int free_run = 1;

        for (i = 0; i < count; i++) {
            if (g_cell_used[start + i]) {
                free_run = 0;
                break;
            }
        }
        if (free_run) {
            for (i = 0; i < count; i++) {
                g_cell_used[start + i] = 1;
                g_cells[start + i] = 0;
            }
            array->offset = start;
            array->count = count;
            return 1;
        }
    }
    return 0;
}

void script_array_free(int handle)
{
    array_slot *array = array_from_handle(handle);

    if (array == 0) {
        return;
    }
    release_cells(array);
    array->used = 0;
    array->dims = 0;
    array->kind = SCRIPT_VALUE_INT;
}

int script_array_dim(int handle, int kind, int dims, const int *sizes)
{
    array_slot *array;
    int count = 1;
    int i;
    int slot;

    if (dims < 1 || dims > SCRIPT_ARRAY_DIMS) {
        g_failed = 1;
        return 0;
    }
    if (handle > 0) {
        array = array_from_handle(handle);
        if (array == 0) {
            g_failed = 1;
            return 0;
        }
    } else {
        for (slot = 0; slot < SCRIPT_ARRAYS_MAX; slot++) {
            if (!g_arrays[slot].used) {
                array = &g_arrays[slot];
                memset(array, 0, sizeof(*array));
                array->used = 1;
                array->offset = -1;
                handle = slot + 1;
                break;
            }
        }
        if (handle <= 0) {
            g_failed = 1;
            return 0;
        }
    }
    release_cells(array);
    for (i = 0; i < dims; i++) {
        if (sizes[i] <= 0 || count > SCRIPT_ARRAY_CELLS / sizes[i]) {
            g_failed = 1;
            array->used = 0;
            return 0;
        }
        count *= sizes[i];
    }
    array->kind = kind;
    array->dims = dims;
    for (i = 0; i < dims; i++) {
        array->sizes[i] = sizes[i];
    }
    if (!allocate_cells(array, count)) {
        g_failed = 1;
        array->used = 0;
        return 0;
    }
    return handle;
}

static int array_index(array_slot *array, const int *indices, int *cell_index)
{
    int offset = 0;
    int i;

    for (i = 0; i < array->dims; i++) {
        if (indices[i] < 0 || indices[i] >= array->sizes[i]) {
            g_failed = 1;
            return 0;
        }
        offset = offset * array->sizes[i] + indices[i];
    }
    *cell_index = array->offset + offset;
    return 1;
}

static int get_value(int handle, const int *indices, int kind)
{
    array_slot *array = array_from_handle(handle);
    int cell_index;
    int value = 0;

    if (array == 0 || array->kind != kind ||
        !array_index(array, indices, &cell_index)) {
        g_failed = 1;
        return 0;
    }
    if (kind == SCRIPT_VALUE_STRING) {
        value = script_string_load((int)g_cells[cell_index]);
    } else if (kind == SCRIPT_VALUE_OBJECT) {
        value = script_object_load((int)g_cells[cell_index]);
    } else {
        value = (int)g_cells[cell_index];
    }
    return value;
}

static int set_value(int handle, const int *indices, int kind, int value)
{
    array_slot *array = array_from_handle(handle);
    int cell_index;

    if (array == 0 || array->kind != kind ||
        !array_index(array, indices, &cell_index)) {
        g_failed = 1;
        if (kind == SCRIPT_VALUE_STRING) {
            script_string_release(value);
        } else if (kind == SCRIPT_VALUE_OBJECT) {
            script_object_release(value);
        }
        return 0;
    }
    if (kind == SCRIPT_VALUE_STRING) {
        script_string_release((int)g_cells[cell_index]);
    } else if (kind == SCRIPT_VALUE_OBJECT) {
        script_object_release((int)g_cells[cell_index]);
    }
    g_cells[cell_index] = (i32_t)value;
    return 0;
}

int script_array_get_int(int handle, const int *indices)
{
    return get_value(handle, indices, SCRIPT_VALUE_INT);
}

int script_array_get_float(int handle, const int *indices)
{
    return get_value(handle, indices, SCRIPT_VALUE_FLOAT);
}

int script_array_get_string(int handle, const int *indices)
{
    return get_value(handle, indices, SCRIPT_VALUE_STRING);
}

int script_array_get_object(int handle, const int *indices)
{
    return get_value(handle, indices, SCRIPT_VALUE_OBJECT);
}

int script_array_set_int(int handle, const int *indices, int value)
{
    return set_value(handle, indices, SCRIPT_VALUE_INT, value);
}

int script_array_set_float(int handle, const int *indices, int value)
{
    return set_value(handle, indices, SCRIPT_VALUE_FLOAT, value);
}

int script_array_set_string(int handle, const int *indices, int value)
{
    return set_value(handle, indices, SCRIPT_VALUE_STRING, value);
}

int script_array_set_object(int handle, const int *indices, int value)
{
    return set_value(handle, indices, SCRIPT_VALUE_OBJECT, value);
}

int script_array_failed(void)
{
    return g_failed;
}

