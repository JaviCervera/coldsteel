/*
 * str.c - bounded string helpers.
 */

#include "core/str.h"

int str_len(const char *text)
{
    int length = 0;

    if (text == 0) {
        return 0;
    }
    while (text[length] != '\0') {
        length++;
    }
    return length;
}

int str_copy(char *dest, int capacity, const char *src)
{
    int i = 0;

    if (dest == 0 || capacity <= 0) {
        return 0;
    }
    if (src != 0) {
        while (src[i] != '\0' && i < capacity - 1) {
            dest[i] = src[i];
            i++;
        }
    }
    dest[i] = '\0';
    return i;
}

int str_append(char *dest, int capacity, const char *src)
{
    int start;

    if (dest == 0 || capacity <= 0) {
        return 0;
    }
    start = str_len(dest);
    if (start >= capacity - 1) {
        dest[capacity - 1] = '\0';
        return 0;
    }
    return str_copy(dest + start, capacity - start, src);
}

int str_eq(const char *a, const char *b)
{
    int i = 0;

    if (a == 0 || b == 0) {
        return a == b;
    }
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) {
            return 0;
        }
        i++;
    }
    return a[i] == b[i];
}

int str_from_uint(char *dest, int capacity, u32_t value)
{
    char digits[10];
    int count = 0;
    int i;

    if (dest == 0 || capacity <= 0) {
        return 0;
    }
    if (value == 0) {
        if (capacity >= 2) {
            dest[0] = '0';
            dest[1] = '\0';
            return 1;
        }
        dest[0] = '\0';
        return 0;
    }
    while (value > 0 && count < (int)sizeof(digits)) {
        digits[count++] = (char)('0' + (int)(value % 10));
        value /= 10;
    }
    {
        int out = count < capacity - 1 ? count : capacity - 1;

        /* Keep the most significant digits when the destination is short. */
        for (i = 0; i < out; i++) {
            dest[i] = digits[count - 1 - i];
        }
        dest[out] = '\0';
        return out;
    }
}

int str_from_int(char *dest, int capacity, i32_t value)
{
    u32_t magnitude;
    int negative;
    int written;

    if (dest == 0 || capacity <= 0) {
        return 0;
    }
    negative = value < 0;
    magnitude = negative ? (u32_t)0 - (u32_t)value : (u32_t)value;
    if (!negative) {
        return str_from_uint(dest, capacity, magnitude);
    }
    if (capacity < 2) {
        dest[0] = '\0';
        return 0;
    }
    dest[0] = '-';
    written = str_from_uint(dest + 1, capacity - 1, magnitude);
    return written + 1;
}
