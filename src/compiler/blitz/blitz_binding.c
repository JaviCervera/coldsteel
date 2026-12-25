/*
 * blitz_binding.c - case-insensitive lookup over the generated API tables.
 */

#include "blitz/blitz_binding.h"

static int lower_char(int c)
{
    if (c >= 'A' && c <= 'Z') {
        return c - 'A' + 'a';
    }
    return c;
}

int blitz_name_eq(const char *a, const char *b)
{
    int i;

    if (a == 0 || b == 0) {
        return a == b;
    }
    for (i = 0; a[i] != '\0' && b[i] != '\0'; i++) {
        if (lower_char((unsigned char)a[i]) != lower_char((unsigned char)b[i])) {
            return 0;
        }
    }
    return a[i] == '\0' && b[i] == '\0';
}

const blitz_api_func *blitz_api_find(const char *name)
{
    int i;

    if (name == 0) {
        return 0;
    }
    for (i = 0; i < blitz_api_func_count; i++) {
        if (blitz_name_eq(blitz_api_funcs[i].name, name)) {
            return &blitz_api_funcs[i];
        }
    }
    return 0;
}

const blitz_api_const *blitz_const_find(const char *name)
{
    int i;

    if (name == 0) {
        return 0;
    }
    for (i = 0; i < blitz_api_const_count; i++) {
        if (blitz_name_eq(blitz_api_consts[i].name, name)) {
            return &blitz_api_consts[i];
        }
    }
    return 0;
}

int blitz_api_is_raw_type(const char *name)
{
    return blitz_name_eq(name, "Ptr") || blitz_name_eq(name, "Memblock");
}

int blitz_api_is_opaque_type(const char *name)
{
    int i;

    if (name == 0 || blitz_api_is_raw_type(name)) {
        return 0;
    }
    for (i = 0; i < blitz_api_opaque_type_count; i++) {
        if (blitz_name_eq(blitz_api_opaque_types[i], name)) {
            return 1;
        }
    }
    return 0;
}
