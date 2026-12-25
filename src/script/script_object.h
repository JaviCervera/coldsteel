#ifndef B3D_SCRIPT_OBJECT_H
#define B3D_SCRIPT_OBJECT_H

/*
 * script_object.h - object pool for SteelBasic custom types.
 *
 * Handles are generation-tagged pool slots. Type lists are intrusive and hold
 * one reference per listed object; New returns a second owned reference.
 * Field metadata is registered by the generated program before any New.
 */

#include "../compiler/core/types.h"

#define SCRIPT_OBJECTS_MAX 4096
#define SCRIPT_OBJECT_FIELDS 64
#define SCRIPT_OBJECT_TYPES 64

enum {
    SCRIPT_VALUE_INT = 0,
    SCRIPT_VALUE_FLOAT,
    SCRIPT_VALUE_STRING,
    SCRIPT_VALUE_OBJECT
};

#ifdef __cplusplus
extern "C" {
#endif

void script_object_init(void);

/* Register one scalar/vector field. `offset` is the first cell. */
void script_object_register_field(int type_id, int offset, int kind, int size);

int script_object_new(int type_id);
int script_object_load(int handle);
int script_object_store(int old_handle, int new_handle);
void script_object_release(int handle);

/* Removes list membership and consumes the passed owned reference. */
int script_object_delete(int handle);
int script_object_delete_each(int type_id);

int script_object_first(int type_id);
int script_object_last(int type_id);

/* Consume the input reference and return an owned neighbour reference. */
int script_object_after_owned(int handle);
int script_object_before_owned(int handle);

int script_object_cast(int type_id, int handle);
int script_object_handle(int owned_handle);
int script_object_equal(int left, int right); /* consumes both */
int script_object_insert(int object, int reference, int after); /* consumes both */

int script_object_get_int(int base, int offset);
int script_object_get_float(int base, int offset);
int script_object_get_string(int base, int offset);
int script_object_get_object(int base, int offset);

int script_object_set_int(int base, int offset, int value);
int script_object_set_float(int base, int offset, int value);
int script_object_set_string(int base, int offset, int value);
int script_object_set_object(int base, int offset, int value);

int script_object_get_vec_int(int base, int offset, int index);
int script_object_get_vec_float(int base, int offset, int index);
int script_object_get_vec_string(int base, int offset, int index);
int script_object_get_vec_object(int base, int offset, int index);

int script_object_set_vec_int(int base, int offset, int index, int value);
int script_object_set_vec_float(int base, int offset, int index, int value);
int script_object_set_vec_string(int base, int offset, int index, int value);
int script_object_set_vec_object(int base, int offset, int index, int value);

int script_object_failed(void);
int script_object_active(void);

#ifdef __cplusplus
}
#endif

#endif /* B3D_SCRIPT_OBJECT_H */
