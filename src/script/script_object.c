/*
 * script_object.c - object pool for SteelBasic custom types.
 */

#include "script_object.h"

#include <string.h>

#include "script_string.h"

#define SLOT_MASK 0xFFF
#define GEN_SHIFT 12

typedef struct {
    int used;
    int type_id;
    int generation;
    int refs;
    int in_list;
    int prev;
    int next;
    i32_t fields[SCRIPT_OBJECT_FIELDS];
} object_slot;

static object_slot g_objects[SCRIPT_OBJECTS_MAX];
static int g_head[SCRIPT_OBJECT_TYPES];
static int g_tail[SCRIPT_OBJECT_TYPES];
static u8_t g_field_kind[SCRIPT_OBJECT_TYPES][SCRIPT_OBJECT_FIELDS];
static u8_t g_field_size[SCRIPT_OBJECT_TYPES][SCRIPT_OBJECT_FIELDS];
static int g_failed;
static int g_active;

void script_object_init(void)
{
    int i;
    int j;

    memset(g_objects, 0, sizeof(g_objects));
    memset(g_field_kind, 0, sizeof(g_field_kind));
    for (i = 0; i < SCRIPT_OBJECT_TYPES; i++) {
        g_head[i] = -1;
        g_tail[i] = -1;
        for (j = 0; j < SCRIPT_OBJECT_FIELDS; j++) {
            g_field_size[i][j] = 1;
        }
    }
    g_failed = 0;
    g_active = 0;
}

void script_object_register_field(int type_id, int offset, int kind, int size)
{
    if (type_id < 0 || type_id >= SCRIPT_OBJECT_TYPES ||
        offset < 0 || offset >= SCRIPT_OBJECT_FIELDS) {
        g_failed = 1;
        return;
    }
    if (size < 1 || offset + size > SCRIPT_OBJECT_FIELDS) {
        g_failed = 1;
        return;
    }
    g_field_kind[type_id][offset] = (u8_t)kind;
    g_field_size[type_id][offset] = (u8_t)size;
}

static object_slot *slot_from_handle(int handle, int *slot_index)
{
    int slot = (handle & SLOT_MASK) - 1;
    int generation = handle >> GEN_SHIFT;

    if (handle == 0 || slot < 0 || slot >= SCRIPT_OBJECTS_MAX) {
        return 0;
    }
    if (g_objects[slot].used == 0 ||
        g_objects[slot].generation != generation) {
        return 0;
    }
    if (slot_index != 0) {
        *slot_index = slot;
    }
    return &g_objects[slot];
}

static int handle_from_slot(int slot)
{
    return (g_objects[slot].generation << GEN_SHIFT) | (slot + 1);
}

static void unlink_slot(int slot)
{
    object_slot *object = &g_objects[slot];
    int type_id = object->type_id;

    if (!object->in_list) {
        return;
    }
    if (object->prev >= 0) {
        g_objects[object->prev].next = object->next;
    } else {
        g_head[type_id] = object->next;
    }
    if (object->next >= 0) {
        g_objects[object->next].prev = object->prev;
    } else {
        g_tail[type_id] = object->prev;
    }
    object->prev = -1;
    object->next = -1;
    object->in_list = 0;
}

static void release_fields(object_slot *object)
{
    int type_id = object->type_id;
    int offset;

    for (offset = 0; offset < SCRIPT_OBJECT_FIELDS; offset++) {
        int kind = g_field_kind[type_id][offset];
        int size = g_field_size[type_id][offset];
        int i;

        if (kind == SCRIPT_VALUE_STRING) {
            for (i = 0; i < size; i++) {
                script_string_release((int)object->fields[offset + i]);
                object->fields[offset + i] = 0;
            }
        } else if (kind == SCRIPT_VALUE_OBJECT) {
            for (i = 0; i < size; i++) {
                script_object_release((int)object->fields[offset + i]);
                object->fields[offset + i] = 0;
            }
        }
    }
}

static void free_slot(int slot)
{
    object_slot *object = &g_objects[slot];

    unlink_slot(slot);
    release_fields(object);
    object->generation = (object->generation + 1) & 0xFFFFF;
    if (object->generation == 0) {
        object->generation = 1;
    }
    object->used = 0;
    object->refs = 0;
    object->type_id = 0;
    if (g_active > 0) {
        g_active--;
    }
}

int script_object_new(int type_id)
{
    int slot;

    if (type_id < 0 || type_id >= SCRIPT_OBJECT_TYPES) {
        g_failed = 1;
        return 0;
    }
    for (slot = 0; slot < SCRIPT_OBJECTS_MAX; slot++) {
        if (!g_objects[slot].used) {
            object_slot *object = &g_objects[slot];
            int generation = object->generation;

            memset(object, 0, sizeof(*object));
            object->used = 1;
            object->type_id = type_id;
            object->generation = generation != 0 ? generation : 1;
            object->refs = 2; /* one list reference, one returned reference */
            object->in_list = 1;
            object->prev = g_tail[type_id];
            object->next = -1;
            if (g_tail[type_id] >= 0) {
                g_objects[g_tail[type_id]].next = slot;
            } else {
                g_head[type_id] = slot;
            }
            g_tail[type_id] = slot;
            g_active++;
            return handle_from_slot(slot);
        }
    }
    g_failed = 1;
    return 0;
}

int script_object_load(int handle)
{
    object_slot *object = slot_from_handle(handle, 0);

    if (object == 0) {
        return 0;
    }
    object->refs++;
    return handle;
}

int script_object_store(int old_handle, int new_handle)
{
    script_object_release(old_handle);
    return new_handle;
}

void script_object_release(int handle)
{
    int slot;
    object_slot *object = slot_from_handle(handle, &slot);

    if (object == 0) {
        return;
    }
    if (object->refs > 0) {
        object->refs--;
    }
    if (object->refs == 0) {
        free_slot(slot);
    }
}

int script_object_delete(int handle)
{
    int slot;
    object_slot *object = slot_from_handle(handle, &slot);

    if (object == 0) {
        return 0;
    }
    if (object->in_list) {
        unlink_slot(slot);
        if (object->refs > 0) {
            object->refs--;
        }
    }
    if (object->refs > 0) {
        object->refs--;
    }
    if (object->refs == 0) {
        free_slot(slot);
    }
    return 0;
}

int script_object_delete_each(int type_id)
{
    int slot;

    if (type_id < 0 || type_id >= SCRIPT_OBJECT_TYPES) {
        return 0;
    }
    slot = g_head[type_id];
    while (slot >= 0) {
        object_slot *object = &g_objects[slot];
        int next = object->next;

        unlink_slot(slot);
        if (object->refs > 0) {
            object->refs--;
        }
        if (object->refs == 0) {
            free_slot(slot);
        }
        slot = next;
    }
    return 0;
}

int script_object_first(int type_id)
{
    int slot;

    if (type_id < 0 || type_id >= SCRIPT_OBJECT_TYPES) {
        return 0;
    }
    slot = g_head[type_id];
    if (slot < 0) {
        return 0;
    }
    g_objects[slot].refs++;
    return handle_from_slot(slot);
}

int script_object_last(int type_id)
{
    int slot;

    if (type_id < 0 || type_id >= SCRIPT_OBJECT_TYPES) {
        return 0;
    }
    slot = g_tail[type_id];
    if (slot < 0) {
        return 0;
    }
    g_objects[slot].refs++;
    return handle_from_slot(slot);
}

int script_object_after_owned(int handle)
{
    int slot;
    object_slot *object = slot_from_handle(handle, &slot);
    int result = 0;

    if (object != 0 && object->next >= 0) {
        result = g_objects[object->next].refs++ >= 0
                     ? handle_from_slot(object->next)
                     : 0;
    }
    script_object_release(handle);
    return result;
}

int script_object_before_owned(int handle)
{
    int slot;
    object_slot *object = slot_from_handle(handle, &slot);
    int result = 0;

    if (object != 0 && object->prev >= 0) {
        result = g_objects[object->prev].refs++ >= 0
                     ? handle_from_slot(object->prev)
                     : 0;
    }
    script_object_release(handle);
    return result;
}

int script_object_cast(int type_id, int handle)
{
    object_slot *object = slot_from_handle(handle, 0);

    if (object == 0 || object->type_id != type_id) {
        return 0;
    }
    object->refs++;
    return handle;
}

int script_object_handle(int owned_handle)
{
    int handle = owned_handle;

    script_object_release(owned_handle);
    return handle;
}

int script_object_equal(int left, int right)
{
    int equal = left == right;

    script_object_release(left);
    script_object_release(right);
    return equal;
}

int script_object_insert(int object_handle, int reference_handle, int after)
{
    int object_slot_index;
    int reference_slot_index;
    object_slot *object = slot_from_handle(object_handle, &object_slot_index);
    object_slot *reference =
        slot_from_handle(reference_handle, &reference_slot_index);

    if (object == 0 || reference == 0) {
        script_object_release(object_handle);
        script_object_release(reference_handle);
        return 0;
    }
    if (object->in_list) {
        unlink_slot(object_slot_index);
    } else {
        object->refs++; /* list membership reference */
        object->in_list = 1;
    }
    object->type_id = reference->type_id;
    if (after) {
        object->prev = reference_slot_index;
        object->next = reference->next;
        if (reference->next >= 0) {
            g_objects[reference->next].prev = object_slot_index;
        } else {
            g_tail[object->type_id] = object_slot_index;
        }
        reference->next = object_slot_index;
    } else {
        object->next = reference_slot_index;
        object->prev = reference->prev;
        if (reference->prev >= 0) {
            g_objects[reference->prev].next = object_slot_index;
        } else {
            g_head[object->type_id] = object_slot_index;
        }
        reference->prev = object_slot_index;
    }
    script_object_release(object_handle);
    script_object_release(reference_handle);
    return 0;
}

static int field_cell(object_slot *object, int offset, int index, int vector,
                      int *cell_index)
{
    int size = g_field_size[object->type_id][offset];

    if (offset < 0 || offset >= SCRIPT_OBJECT_FIELDS) {
        g_failed = 1;
        return 0;
    }
    if (vector) {
        if (index < 0 || index >= size) {
            g_failed = 1;
            return 0;
        }
        *cell_index = offset + index;
    } else {
        *cell_index = offset;
    }
    return 1;
}

int script_object_get_int(int base, int offset)
{
    int slot;
    object_slot *object = slot_from_handle(base, &slot);
    int cell_index;
    int value = 0;

    if (object != 0 && field_cell(object, offset, 0, 0, &cell_index)) {
        value = (int)object->fields[cell_index];
    }
    script_object_release(base);
    return value;
}

int script_object_get_float(int base, int offset)
{
    return script_object_get_int(base, offset);
}

int script_object_get_string(int base, int offset)
{
    int slot;
    object_slot *object = slot_from_handle(base, &slot);
    int cell_index;
    int value = 0;

    if (object != 0 && field_cell(object, offset, 0, 0, &cell_index)) {
        value = script_string_load((int)object->fields[cell_index]);
    }
    script_object_release(base);
    return value;
}

int script_object_get_object(int base, int offset)
{
    int slot;
    object_slot *object = slot_from_handle(base, &slot);
    int cell_index;
    int value = 0;

    if (object != 0 && field_cell(object, offset, 0, 0, &cell_index)) {
        value = script_object_load((int)object->fields[cell_index]);
    }
    script_object_release(base);
    return value;
}

int script_object_set_int(int base, int offset, int value)
{
    int slot;
    object_slot *object = slot_from_handle(base, &slot);
    int cell_index;

    if (object != 0 && field_cell(object, offset, 0, 0, &cell_index)) {
        object->fields[cell_index] = (i32_t)value;
    }
    script_object_release(base);
    return 0;
}

int script_object_set_float(int base, int offset, int value)
{
    return script_object_set_int(base, offset, value);
}

int script_object_set_string(int base, int offset, int value)
{
    int slot;
    object_slot *object = slot_from_handle(base, &slot);
    int cell_index;

    if (object != 0 && field_cell(object, offset, 0, 0, &cell_index)) {
        script_string_release((int)object->fields[cell_index]);
        object->fields[cell_index] = (i32_t)value;
    } else {
        script_string_release(value);
    }
    script_object_release(base);
    return 0;
}

int script_object_set_object(int base, int offset, int value)
{
    int slot;
    object_slot *object = slot_from_handle(base, &slot);
    int cell_index;

    if (object != 0 && field_cell(object, offset, 0, 0, &cell_index)) {
        script_object_release((int)object->fields[cell_index]);
        object->fields[cell_index] = (i32_t)value;
    } else {
        script_object_release(value);
    }
    script_object_release(base);
    return 0;
}

#define DEFINE_VECTOR_GET(name, kind, load_call) \
    int script_object_get_vec_##name(int base, int offset, int index) \
    { \
        int slot; \
        object_slot *object = slot_from_handle(base, &slot); \
        int cell_index; \
        int value = 0; \
        if (object != 0 && field_cell(object, offset, index, 1, &cell_index)) { \
            value = load_call((int)object->fields[cell_index]); \
        } \
        script_object_release(base); \
        return value; \
    }

static int raw_value(int value) { return value; }
DEFINE_VECTOR_GET(int, SCRIPT_VALUE_INT, raw_value)
DEFINE_VECTOR_GET(float, SCRIPT_VALUE_FLOAT, raw_value)
DEFINE_VECTOR_GET(string, SCRIPT_VALUE_STRING, script_string_load)
DEFINE_VECTOR_GET(object, SCRIPT_VALUE_OBJECT, script_object_load)

#define DEFINE_VECTOR_SET(name, store_call) \
    int script_object_set_vec_##name(int base, int offset, int index, int value) \
    { \
        int slot; \
        object_slot *object = slot_from_handle(base, &slot); \
        int cell_index; \
        if (object != 0 && field_cell(object, offset, index, 1, &cell_index)) { \
            store_call((int *)&object->fields[cell_index], value); \
        } else { \
            store_call(0, value); \
        } \
        script_object_release(base); \
        return 0; \
    }

static void store_raw(int *cell_ptr, int value)
{
    if (cell_ptr != 0) {
        *cell_ptr = value;
    }
}

static void store_string(int *cell_ptr, int value)
{
    if (cell_ptr != 0) {
        script_string_release(*cell_ptr);
        *cell_ptr = value;
    } else {
        script_string_release(value);
    }
}

static void store_object(int *cell_ptr, int value)
{
    if (cell_ptr != 0) {
        script_object_release(*cell_ptr);
        *cell_ptr = value;
    } else {
        script_object_release(value);
    }
}

DEFINE_VECTOR_SET(int, store_raw)
DEFINE_VECTOR_SET(float, store_raw)
DEFINE_VECTOR_SET(string, store_string)
DEFINE_VECTOR_SET(object, store_object)

int script_object_failed(void)
{
    return g_failed;
}

int script_object_active(void)
{
    return g_active;
}

