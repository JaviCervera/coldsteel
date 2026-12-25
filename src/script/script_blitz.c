/*
 * script_blitz.c - language helpers for generated SteelBasic Pawn.
 *
 * Callers pass owned string handles to consuming helpers. Float values are
 * IEEE-754 single-precision bit patterns stored in 32-bit AMX cells.
 */

#include "script_blitz.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "script_array.h"
#include "script_data.h"
#include "script_float.h"
#include "script_math.h"
#include "script_object.h"
#include "script_pointer.h"
#include "script_string.h"

static cell AMX_NATIVE_CALL bb_obj_register_field(AMX *amx, const cell *params)
{
    (void)amx;
    script_object_register_field((int)params[1], (int)params[2],
                                 (int)params[3], (int)params[4]);
    return 0;
}

static cell AMX_NATIVE_CALL bb_obj_new(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_new((int)params[1]);
}

static cell AMX_NATIVE_CALL bb_obj_load(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_load((int)params[1]);
}

static cell AMX_NATIVE_CALL bb_obj_store(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_store((int)params[1], (int)params[2]);
}

static cell AMX_NATIVE_CALL bb_obj_release(AMX *amx, const cell *params)
{
    (void)amx;
    script_object_release((int)params[1]);
    return 0;
}

static cell AMX_NATIVE_CALL bb_obj_delete(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_delete((int)params[1]);
}

static cell AMX_NATIVE_CALL bb_obj_delete_each(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_delete_each((int)params[1]);
}

static cell AMX_NATIVE_CALL bb_obj_first(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_first((int)params[1]);
}

static cell AMX_NATIVE_CALL bb_obj_last(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_last((int)params[1]);
}

static cell AMX_NATIVE_CALL bb_obj_after(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_after_owned((int)params[1]);
}

static cell AMX_NATIVE_CALL bb_obj_before(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_before_owned((int)params[1]);
}

static cell AMX_NATIVE_CALL bb_obj_cast(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_cast((int)params[1], (int)params[2]);
}

static cell AMX_NATIVE_CALL bb_obj_handle(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_handle((int)params[1]);
}

static cell AMX_NATIVE_CALL bb_obj_equal(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_equal((int)params[1], (int)params[2]);
}

static cell AMX_NATIVE_CALL bb_obj_insert(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_insert((int)params[1], (int)params[2],
                                      (int)params[3]);
}

static cell AMX_NATIVE_CALL bb_obj_get_int(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_get_int((int)params[1], (int)params[2]);
}

static cell AMX_NATIVE_CALL bb_obj_get_float(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_get_float((int)params[1], (int)params[2]);
}

static cell AMX_NATIVE_CALL bb_obj_get_string(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_get_string((int)params[1], (int)params[2]);
}

static cell AMX_NATIVE_CALL bb_obj_get_object(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_get_object((int)params[1], (int)params[2]);
}

static cell AMX_NATIVE_CALL bb_obj_set_int(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_set_int((int)params[1], (int)params[2],
                                       (int)params[3]);
}

static cell AMX_NATIVE_CALL bb_obj_set_float(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_set_float((int)params[1], (int)params[2],
                                         (int)params[3]);
}

static cell AMX_NATIVE_CALL bb_obj_set_string(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_set_string((int)params[1], (int)params[2],
                                          (int)params[3]);
}

static cell AMX_NATIVE_CALL bb_obj_set_object(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_set_object((int)params[1], (int)params[2],
                                          (int)params[3]);
}

static cell AMX_NATIVE_CALL bb_obj_get_vec_int(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_get_vec_int((int)params[1], (int)params[2],
                                           (int)params[3]);
}

static cell AMX_NATIVE_CALL bb_obj_get_vec_float(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_get_vec_float((int)params[1], (int)params[2],
                                             (int)params[3]);
}

static cell AMX_NATIVE_CALL bb_obj_get_vec_string(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_get_vec_string((int)params[1], (int)params[2],
                                              (int)params[3]);
}

static cell AMX_NATIVE_CALL bb_obj_get_vec_object(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_get_vec_object((int)params[1], (int)params[2],
                                              (int)params[3]);
}

static cell AMX_NATIVE_CALL bb_obj_set_vec_int(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_set_vec_int((int)params[1], (int)params[2],
                                           (int)params[3], (int)params[4]);
}

static cell AMX_NATIVE_CALL bb_obj_set_vec_float(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_set_vec_float((int)params[1], (int)params[2],
                                             (int)params[3], (int)params[4]);
}

static cell AMX_NATIVE_CALL bb_obj_set_vec_string(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_set_vec_string((int)params[1], (int)params[2],
                                              (int)params[3], (int)params[4]);
}

static cell AMX_NATIVE_CALL bb_obj_set_vec_object(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_object_set_vec_object((int)params[1], (int)params[2],
                                              (int)params[3], (int)params[4]);
}

static cell AMX_NATIVE_CALL bb_array_dim(AMX *amx, const cell *params)
{
    int sizes[SCRIPT_ARRAY_DIMS];
    int dims = (int)params[3];
    int i;

    (void)amx;
    if (dims < 1 || dims > SCRIPT_ARRAY_DIMS) {
        return 0;
    }
    for (i = 0; i < dims; i++) {
        sizes[i] = (int)params[4 + i];
    }
    return (cell)script_array_dim((int)params[1], (int)params[2], dims, sizes);
}

static void array_indices(const cell *params, int *indices)
{
    int i;

    for (i = 0; i < SCRIPT_ARRAY_DIMS; i++) {
        indices[i] = (int)params[2 + i];
    }
}

static cell AMX_NATIVE_CALL bb_array_free(AMX *amx, const cell *params)
{
    (void)amx;
    script_array_free((int)params[1]);
    return 0;
}

static cell AMX_NATIVE_CALL bb_array_get_int(AMX *amx, const cell *params)
{
    int indices[SCRIPT_ARRAY_DIMS];

    (void)amx;
    array_indices(params, indices);
    return (cell)script_array_get_int((int)params[1], indices);
}

static cell AMX_NATIVE_CALL bb_array_get_float(AMX *amx, const cell *params)
{
    int indices[SCRIPT_ARRAY_DIMS];

    (void)amx;
    array_indices(params, indices);
    return (cell)script_array_get_float((int)params[1], indices);
}

static cell AMX_NATIVE_CALL bb_array_get_string(AMX *amx, const cell *params)
{
    int indices[SCRIPT_ARRAY_DIMS];

    (void)amx;
    array_indices(params, indices);
    return (cell)script_array_get_string((int)params[1], indices);
}

static cell AMX_NATIVE_CALL bb_array_get_object(AMX *amx, const cell *params)
{
    int indices[SCRIPT_ARRAY_DIMS];

    (void)amx;
    array_indices(params, indices);
    return (cell)script_array_get_object((int)params[1], indices);
}

static cell AMX_NATIVE_CALL bb_array_set_int(AMX *amx, const cell *params)
{
    int indices[SCRIPT_ARRAY_DIMS];

    (void)amx;
    array_indices(params, indices);
    return (cell)script_array_set_int((int)params[1], indices,
                                      (int)params[10]);
}

static cell AMX_NATIVE_CALL bb_array_set_float(AMX *amx, const cell *params)
{
    int indices[SCRIPT_ARRAY_DIMS];

    (void)amx;
    array_indices(params, indices);
    return (cell)script_array_set_float((int)params[1], indices,
                                        (int)params[10]);
}

static cell AMX_NATIVE_CALL bb_array_set_string(AMX *amx, const cell *params)
{
    int indices[SCRIPT_ARRAY_DIMS];

    (void)amx;
    array_indices(params, indices);
    return (cell)script_array_set_string((int)params[1], indices,
                                         (int)params[10]);
}

static cell AMX_NATIVE_CALL bb_array_set_object(AMX *amx, const cell *params)
{
    int indices[SCRIPT_ARRAY_DIMS];

    (void)amx;
    array_indices(params, indices);
    return (cell)script_array_set_object((int)params[1], indices,
                                         (int)params[10]);
}

static cell AMX_NATIVE_CALL bb_data_add_int(AMX *amx, const cell *params)
{
    (void)amx;
    script_data_add_int((i32_t)params[1]);
    return 0;
}

static cell AMX_NATIVE_CALL bb_data_add_float(AMX *amx, const cell *params)
{
    (void)amx;
    script_data_add_float((int)params[1]);
    return 0;
}

static cell AMX_NATIVE_CALL bb_data_add_string(AMX *amx, const cell *params)
{
    (void)amx;
    script_data_add_string((int)params[1]);
    return 0;
}

static cell AMX_NATIVE_CALL bb_data_read_int(AMX *amx, const cell *params)
{
    (void)amx;
    (void)params;
    return (cell)script_data_read_int();
}

static cell AMX_NATIVE_CALL bb_data_read_float(AMX *amx, const cell *params)
{
    (void)amx;
    (void)params;
    return (cell)script_data_read_float();
}

static cell AMX_NATIVE_CALL bb_data_read_string(AMX *amx, const cell *params)
{
    (void)amx;
    (void)params;
    return (cell)script_data_read_string();
}

static cell AMX_NATIVE_CALL bb_data_restore(AMX *amx, const cell *params)
{
    (void)amx;
    script_data_restore((int)params[1]);
    return 0;
}

static cell AMX_NATIVE_CALL bb_str_new(AMX *amx, const cell *params)
{
    cell *address = amx_Address(amx, params[1]);
    int length = 0;
    char *text;
    int result;

    amx_StrLen(address, &length);
    text = (char *)malloc((size_t)length + 1);
    if (text == 0) {
        return 0;
    }
    amx_GetString(text, address, 0, (size_t)length + 1);
    result = script_string_new(text);
    free(text);
    return (cell)result;
}

static cell AMX_NATIVE_CALL bb_str_load(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_string_load((int)params[1]);
}

static cell AMX_NATIVE_CALL bb_str_store(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_string_store((int)params[1], (int)params[2]);
}

static cell AMX_NATIVE_CALL bb_str_release(AMX *amx, const cell *params)
{
    (void)amx;
    script_string_release((int)params[1]);
    return 0;
}

static cell AMX_NATIVE_CALL bb_str_concat(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_string_concat((int)params[1], (int)params[2]);
}

static cell AMX_NATIVE_CALL bb_str_compare(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_string_compare((int)params[1], (int)params[2]);
}

static cell AMX_NATIVE_CALL bb_str_from_int(AMX *amx, const cell *params)
{
    char text[32];

    (void)amx;
    sprintf(text, "%d", (int)params[1]);
    return (cell)script_string_new(text);
}

static cell AMX_NATIVE_CALL bb_str_from_float(AMX *amx, const cell *params)
{
    char text[64];

    (void)amx;
    script_format_float(text, (int)sizeof(text),
                        script_float_from_bits((unsigned int)params[1]));
    return (cell)script_string_new(text);
}

static cell AMX_NATIVE_CALL bb_str_to_int(AMX *amx, const cell *params)
{
    const char *text = script_string_ptr((int)params[1]);
    u32_t value = 0;
    int negative = 0;
    int i = 0;

    (void)amx;
    while (text[i] == ' ' || text[i] == '\t') {
        i++;
    }
    if (text[i] == '-' || text[i] == '+') {
        negative = text[i] == '-';
        i++;
    }
    while (text[i] >= '0' && text[i] <= '9') {
        value = value * 10u + (u32_t)(text[i] - '0');
        i++;
    }
    script_string_release((int)params[1]);
    return (cell)(negative ? -(i32_t)value : (i32_t)value);
}

static cell AMX_NATIVE_CALL bb_str_to_float(AMX *amx, const cell *params)
{
    const char *text = script_string_ptr((int)params[1]);
    float value = (float)strtod(text, 0);

    (void)amx;
    script_string_release((int)params[1]);
    return (cell)script_float_bits(value);
}

static cell AMX_NATIVE_CALL bb_float_to_int(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_float_to_int(
        script_float_from_bits((unsigned int)params[1]));
}

static cell AMX_NATIVE_CALL bb_float_sgn(AMX *amx, const cell *params)
{
    float value = script_float_from_bits((unsigned int)params[1]);

    (void)amx;
    if (value > 0.0f) {
        return (cell)script_float_bits(1.0f);
    }
    if (value < 0.0f) {
        return (cell)script_float_bits(-1.0f);
    }
    return 0;
}

static cell AMX_NATIVE_CALL bb_float_mod(AMX *amx, const cell *params)
{
    float left = script_float_from_bits((unsigned int)params[1]);
    float right = script_float_from_bits((unsigned int)params[2]);

    (void)amx;
    if (right == 0.0f) {
        return 0;
    }
    return (cell)script_float_bits((float)fmodf(left, right));
}

static cell AMX_NATIVE_CALL bb_math_exp(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_float_bits(
        script_math_exp(script_float_from_bits((unsigned int)params[1])));
}

static cell AMX_NATIVE_CALL bb_math_log(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_float_bits(
        script_math_log(script_float_from_bits((unsigned int)params[1])));
}

static cell AMX_NATIVE_CALL bb_math_log10(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_float_bits(
        script_math_log10(script_float_from_bits((unsigned int)params[1])));
}

static cell AMX_NATIVE_CALL bb_math_pow(AMX *amx, const cell *params)
{
    (void)amx;
    return (cell)script_float_bits(script_math_pow(
        script_float_from_bits((unsigned int)params[1]),
        script_float_from_bits((unsigned int)params[2])));
}

static cell AMX_NATIVE_CALL bb_gosub_overflow(AMX *amx, const cell *params);

const AMX_NATIVE_INFO blitz_natives[] = {
    {"bb_obj_register_field", bb_obj_register_field},
    {"bb_obj_new", bb_obj_new},
    {"bb_obj_load", bb_obj_load},
    {"bb_obj_store", bb_obj_store},
    {"bb_obj_release", bb_obj_release},
    {"bb_obj_delete", bb_obj_delete},
    {"bb_obj_delete_each", bb_obj_delete_each},
    {"bb_obj_first", bb_obj_first},
    {"bb_obj_last", bb_obj_last},
    {"bb_obj_after", bb_obj_after},
    {"bb_obj_before", bb_obj_before},
    {"bb_obj_cast", bb_obj_cast},
    {"bb_obj_handle", bb_obj_handle},
    {"bb_obj_equal", bb_obj_equal},
    {"bb_obj_insert", bb_obj_insert},
    {"bb_obj_get_int", bb_obj_get_int},
    {"bb_obj_get_float", bb_obj_get_float},
    {"bb_obj_get_string", bb_obj_get_string},
    {"bb_obj_get_object", bb_obj_get_object},
    {"bb_obj_set_int", bb_obj_set_int},
    {"bb_obj_set_float", bb_obj_set_float},
    {"bb_obj_set_string", bb_obj_set_string},
    {"bb_obj_set_object", bb_obj_set_object},
    {"bb_obj_get_vec_int", bb_obj_get_vec_int},
    {"bb_obj_get_vec_float", bb_obj_get_vec_float},
    {"bb_obj_get_vec_string", bb_obj_get_vec_string},
    {"bb_obj_get_vec_object", bb_obj_get_vec_object},
    {"bb_obj_set_vec_int", bb_obj_set_vec_int},
    {"bb_obj_set_vec_float", bb_obj_set_vec_float},
    {"bb_obj_set_vec_string", bb_obj_set_vec_string},
    {"bb_obj_set_vec_object", bb_obj_set_vec_object},
    {"bb_array_dim", bb_array_dim},
    {"bb_array_free", bb_array_free},
    {"bb_array_get_int", bb_array_get_int},
    {"bb_array_get_float", bb_array_get_float},
    {"bb_array_get_string", bb_array_get_string},
    {"bb_array_get_object", bb_array_get_object},
    {"bb_array_set_int", bb_array_set_int},
    {"bb_array_set_float", bb_array_set_float},
    {"bb_array_set_string", bb_array_set_string},
    {"bb_array_set_object", bb_array_set_object},
    {"bb_data_add_int", bb_data_add_int},
    {"bb_data_add_float", bb_data_add_float},
    {"bb_data_add_string", bb_data_add_string},
    {"bb_data_read_int", bb_data_read_int},
    {"bb_data_read_float", bb_data_read_float},
    {"bb_data_read_string", bb_data_read_string},
    {"bb_data_restore", bb_data_restore},
    {"bb_math_exp", bb_math_exp},
    {"bb_math_log", bb_math_log},
    {"bb_math_log10", bb_math_log10},
    {"bb_math_pow", bb_math_pow},
    {"bb_str_new", bb_str_new},
    {"bb_str_load", bb_str_load},
    {"bb_str_store", bb_str_store},
    {"bb_str_release", bb_str_release},
    {"bb_str_concat", bb_str_concat},
    {"bb_str_compare", bb_str_compare},
    {"bb_str_from_int", bb_str_from_int},
    {"bb_str_from_float", bb_str_from_float},
    {"bb_str_to_int", bb_str_to_int},
    {"bb_str_to_float", bb_str_to_float},
    {"bb_float_to_int", bb_float_to_int},
    {"bb_float_sgn", bb_float_sgn},
    {"bb_float_mod", bb_float_mod},
    {"bb_gosub_overflow", bb_gosub_overflow},
    {0, 0}
};

static int g_gosub_overflow;

void script_blitz_init(void)
{
    script_pointer_reset();
    script_string_init();
    script_object_init();
    script_array_init();
    script_data_init();
    script_math_init();
    g_gosub_overflow = 0;
}

void script_blitz_shutdown(void)
{
    script_string_shutdown();
    script_pointer_reset();
}

int script_blitz_failed(void)
{
    return g_gosub_overflow || script_string_failed() ||
           script_object_failed() || script_array_failed() ||
           script_data_failed() || script_math_failed();
}

static cell AMX_NATIVE_CALL bb_gosub_overflow(AMX *amx, const cell *params)
{
    (void)amx;
    (void)params;
    g_gosub_overflow = 1;
    return 0;
}

const char *script_blitz_failure(void)
{
    if (g_gosub_overflow) {
        return "gosub";
    }
    if (script_string_failed()) {
        return "string";
    }
    if (script_object_failed()) {
        return "object";
    }
    if (script_array_failed()) {
        return "array";
    }
    if (script_data_failed()) {
        return "data";
    }
    if (script_math_failed()) {
        return "math";
    }
    return 0;
}
