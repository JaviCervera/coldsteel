#include "script_float.h"

#include <stdio.h>

unsigned int script_float_bits(float value)
{
    union {
        float f;
        unsigned int u;
    } convert;

    convert.f = value;
    return convert.u;
}

float script_float_from_bits(unsigned int bits)
{
    union {
        float f;
        unsigned int u;
    } convert;

    convert.u = bits;
    return convert.f;
}

int script_float_to_int(float value)
{
    int whole;
    float fraction;

    if (!(value == value)) {
        return 0;
    }
    if (value >= 2147483648.0f) {
        return 2147483647;
    }
    if (value <= -2147483648.0f) {
        return (int)(-2147483647 - 1);
    }
    whole = (int)value;
    fraction = value - (float)whole;
    if (fraction >= 0.0f) {
        if (fraction > 0.5f) {
            return whole + 1;
        }
        if (fraction < 0.5f) {
            return whole;
        }
        return (whole & 1) ? whole + 1 : whole;
    }
    if (fraction < -0.5f) {
        return whole - 1;
    }
    if (fraction > -0.5f) {
        return whole;
    }
    return (whole & 1) ? whole - 1 : whole;
}

void script_format_float(char *buffer, int capacity, float value)
{
    if (buffer == 0 || capacity <= 0) {
        return;
    }
    sprintf(buffer, "%.6g", (double)value);
}
