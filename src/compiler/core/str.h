#ifndef B3D_CORE_STR_H
#define B3D_CORE_STR_H

/*
 * str.h - bounded string helpers.
 *
 * Every function takes the destination capacity and always NUL-terminates.
 * There is no allocation and no unbounded libc string function. Lengths are
 * in bytes, not characters.
 */

#include "core/types.h"

/* Length up to the first NUL. NULL has length 0. */
int str_len(const char *text);

/* Copy at most capacity-1 bytes. Returns the number of bytes copied. */
int str_copy(char *dest, int capacity, const char *src);

/* Append at most capacity-1 bytes. Returns the number appended. */
int str_append(char *dest, int capacity, const char *src);

/* 1 when both strings are equal; NULL compares equal to NULL. */
int str_eq(const char *a, const char *b);

/* Decimal formatting. Returns the number of characters written. */
int str_from_int(char *dest, int capacity, i32_t value);
int str_from_uint(char *dest, int capacity, u32_t value);

#endif /* B3D_CORE_STR_H */
