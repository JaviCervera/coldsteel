#include "core/float_util.h"

i32_t float_to_int_even(f32_t value)
{
    i32_t whole;
    f32_t fraction;

    if (!(value == value)) {
        return 0;
    }
    if (value >= 2147483648.0f) {
        return 2147483647;
    }
    if (value <= -2147483648.0f) {
        return (i32_t)(-2147483647 - 1);
    }
    whole = (i32_t)value;
    fraction = value - (f32_t)whole;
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

u32_t float_bits(f32_t value)
{
    union {
        f32_t f;
        u32_t u;
    } convert;

    convert.f = value;
    return convert.u;
}

f32_t float_from_bits(u32_t bits)
{
    union {
        f32_t f;
        u32_t u;
    } convert;

    convert.u = bits;
    return convert.f;
}
