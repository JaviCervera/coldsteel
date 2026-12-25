#ifndef B3D_SCRIPT_ARRAY_H
#define B3D_SCRIPT_ARRAY_H

/*
 * script_array.h - SteelBasic Dim array storage.
 *
 * Array handles are one-based pool slots. Bounds passed to script_array_dim
 * are element counts (the inclusive Blitz bound plus one). Storage is a
 * contiguous run in a fixed 32K-cell pool; re-dim releases string/object cells
 * before reallocating.
 */

#include "../compiler/core/types.h"

#define SCRIPT_ARRAYS_MAX 256
#define SCRIPT_ARRAY_CELLS 262144
#define SCRIPT_ARRAY_DIMS 8

#ifdef __cplusplus
extern "C" {
#endif

void script_array_init(void);

int script_array_dim(int handle, int kind, int dims, const int *sizes);
void script_array_free(int handle);
int script_array_get_int(int handle, const int *indices);
int script_array_get_float(int handle, const int *indices);
int script_array_get_string(int handle, const int *indices);
int script_array_get_object(int handle, const int *indices);
int script_array_set_int(int handle, const int *indices, int value);
int script_array_set_float(int handle, const int *indices, int value);
int script_array_set_string(int handle, const int *indices, int value);
int script_array_set_object(int handle, const int *indices, int value);
int script_array_failed(void);

#ifdef __cplusplus
}
#endif

#endif /* B3D_SCRIPT_ARRAY_H */
